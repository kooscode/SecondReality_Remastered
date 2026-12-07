// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The remaster's own credit, in the black the 1993 demo opened with before its first title (parts.hpp): embers drift in
// the dark from the first frame, then swirl in and settle, line after line, into "REMASTERED BY" (orange), "TEAM
// ASSEMBLY" (blue) and "WITH XODK" (green), written in a geometric tech font (render/tech_font.hpp). Each line resolves
// as a hologram as its sparks arrive, glitching into place: thin bright edges round a faint inner gradient, fine
// scanlines with a scan bar running down them, corner brackets closing in round it and a thin line drawn out under it.
// A band of light sweeps across the letters with a lens flare riding it; then they overload to white and burst outward
// in streaks, a shockwave running out, and the screen is black again well before "A Future Crew Production".
//
// The screen is 16-bit (dithered): faint additive light drawn on it bands. So everything soft (the sparks' glow, the
// letters' halo, the flare, the shockwave, a deep blue light behind) is added up in a small 32-bit target, streamed out
// from the middle into light rays (render::BlurRadially), and put on the screen once through the register combiners
// with a soft shoulder, where the GPU's dithering keeps it smooth. Only the sharp parts (the letters, the sparks' small
// bright cores, the flare's glint) are drawn on the screen itself.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>
#include <string_view>
#include <vector>

#include "parts/parts.hpp"
#include "render/render_target.hpp"
#include "render/sprites.hpp"
#include "render/tech_font.hpp"
#include "render/text.hpp"

namespace {

constexpr float SCREEN_WIDTH = 1280.0f;
constexpr float SCREEN_HEIGHT = 720.0f;
constexpr float FULL_TURN = 2.0f * std::numbers::pi_v<float>;

// --- The script, in seconds into ALKU

constexpr double SWEEP_START = 6.0;
constexpr double SWEEP_END = 8.8;
constexpr double HEAT_START = 10.4;
constexpr double BURST_START = 11.2;
constexpr double BURST_END = 14.4;

// A line of the credit: its text, where the middle of its letters sits on the screen, its size (screen pixels a unit of
// the tech font's grid), the spacing of its sparks, its colour, and when its sparks set out and when they have settled.
struct CreditLine {
    std::string_view text;
    float centreY;
    float unit;
    float sparkSpacing;
    float colour[3];
    double gatherStart;
    double gatherEnd;
};

constexpr std::array LINES = {
    CreditLine{"REMASTERED BY", 240.0f, 4.2f, 3.0f, {1.0f, 0.5f, 0.12f}, 0.0, 3.0},
    CreditLine{"TEAM ASSEMBLY", 352.0f, 6.6f, 3.3f, {0.22f, 0.55f, 1.0f}, 1.6, 4.8},
    CreditLine{"WITH XODK", 466.0f, 5.2f, 3.0f, {0.2f, 1.0f, 0.42f}, 3.2, 6.0},
};

// The line the flare rides along, and the sweep's slant (screen pixels across per pixel down).
constexpr size_t FLARE_LINE = 1;
constexpr float SWEEP_SLANT = 0.35f;
constexpr float SWEEP_WIDTH = 150.0f;

// Each line as laid out at the start: its letters' top, and their extent on the screen.
struct LineLayout {
    float top = 0.0f;
    float lettersTop = 0.0f;
    float lettersBottom = 0.0f;
    float left = 0.0f;
    float right = 0.0f;
};

std::array<LineLayout, LINES.size()> layouts;

// The soft layers' target (a fraction of the screen, 32-bit), and the two the light rays are blurred in.
constexpr int GLOW_WIDTH = 512;
constexpr int GLOW_HEIGHT = 256;
constexpr int RAY_WIDTH = 256;
constexpr int RAY_HEIGHT = 128;
constexpr float GLOW_SCALE = GLOW_WIDTH / SCREEN_WIDTH;
constexpr float RAY_STEP = 1.003f;

// The soft layers are drawn GLOW_LEVEL times brighter into the target than they are shown, for more of its 8 bits a
// channel in the faint light (fewer steps for the dithering to hide).
constexpr float GLOW_LEVEL = 2.0f;

render::RenderTarget glowTarget;
std::array<render::RenderTarget, 2> rayTargets;

// The textures: the soft dot, a lens ghost (a ring with a faint disc inside), the shockwave's ring, the letters' inner
// gradient down them, the sweep's band of light across them, and the hologram's scanlines and scan bar.
GLuint dotTexture = 0;
GLuint ghostTexture = 0;
GLuint ringTexture = 0;
GLuint gradientTexture = 0;
GLuint sweepTexture = 0;
GLuint scanTexture = 0;

// Smooth 0 to 1 as seconds go from start to end.
float Ease(double seconds, double start, double end)
{
    double share = std::clamp((seconds - start) / (end - start), 0.0, 1.0);
    return static_cast<float>(share * share * (3.0 - 2.0 * share));
}

// How far between 0 and 1, eased out (fast, then settling).
float SettleShare(double seconds, double start, double end)
{
    double share = std::clamp((seconds - start) / (end - start), 0.0, 1.0);
    double left = 1.0 - share;
    return static_cast<float>(1.0 - left * left * left);
}

// How much the letters of line show: lit as their sparks arrive, gone as they burst.
float LettersShown(const CreditLine &line, double seconds)
{
    return Ease(seconds, line.gatherEnd - 1.0, line.gatherEnd + 0.3) * (1.0f - Ease(seconds, BURST_START - 0.05, BURST_START + 0.3));
}

// How hard line glitches: while it resolves out of its sparks, and as it overloads before the burst.
float Glitch(const CreditLine &line, double seconds)
{
    float resolving = 1.0f - Ease(seconds, line.gatherEnd - 0.9, line.gatherEnd + 0.4);
    float overload = Ease(seconds, BURST_START - 0.45, BURST_START);
    return seconds < line.gatherEnd - 1.0 ? 0.0f : std::max(resolving, 0.6f * overload);
}

// A number 0 to 1 fixed by a and b: the glitches' noise.
float Noise(int a, int b)
{
    auto value = static_cast<uint32_t>(a) * 2654435761u + static_cast<uint32_t>(b) * 40503u + 977u;
    value ^= value >> 15;
    value *= 2246822519u;
    value ^= value >> 13;
    return static_cast<float>(value & 0xFFFF) / 65535.0f;
}

// How white-hot the letters are, before they burst.
float Heat(double seconds)
{
    return Ease(seconds, HEAT_START, BURST_START) * (1.0f - Ease(seconds, BURST_START + 0.1, BURST_START + 0.6));
}

// Where the sweep's band crosses the flare line's middle, on the screen.
float SweepX(double seconds)
{
    double share = (seconds - SWEEP_START) / (SWEEP_END - SWEEP_START);
    return static_cast<float>(-300.0 + (SCREEN_WIDTH + 600.0) * share);
}

// --- Textures

GLuint MakeTexture(GLenum format, int width, int height, const std::vector<uint8_t> &texels)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), width, height, 0, format, GL_UNSIGNED_BYTE, texels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return texture;
}

// A ring at 0.88 of the radius, width wide (in radii), with a disc inside it as strong as inside (a camera lens's ghosts
// have one; a shockwave none).
GLuint MakeRingTexture(float width, float inside)
{
    constexpr int SIZE = 128;
    std::vector<uint8_t> alpha(static_cast<size_t>(SIZE * SIZE));
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            float dx = (static_cast<float>(x) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float dy = (static_cast<float>(y) + 0.5f) / (SIZE / 2.0f) - 1.0f;
            float radius = std::sqrt(dx * dx + dy * dy);
            float disc = std::clamp((0.96f - radius) / 0.06f, 0.0f, 1.0f);
            float rim = std::exp(-std::pow((radius - 0.88f) / width, 2.0f));
            alpha[static_cast<size_t>(y * SIZE + x)] = static_cast<uint8_t>(255.0f * std::min(1.0f, inside * disc + rim));
        }
    }
    return MakeTexture(GL_ALPHA, SIZE, SIZE, alpha);
}

// Down the letters, top (t = 0) to bottom: the hologram's inner light, strongest at the top, fading a little down,
// with a faint band across the middle.
GLuint MakeGradientTexture()
{
    constexpr int HEIGHT = 64;
    std::vector<uint8_t> luminance(static_cast<size_t>(4 * HEIGHT));
    for (int row = 0; row < HEIGHT; row++) {
        float t = (static_cast<float>(row) + 0.5f) / HEIGHT;
        float level = 1.0f - 0.3f * t + 0.12f * std::exp(-std::pow((t - 0.5f) / 0.04f, 2.0f));
        for (int column = 0; column < 4; column++)
            luminance[static_cast<size_t>(row * 4 + column)] = static_cast<uint8_t>(255.0f * std::clamp(level, 0.0f, 1.0f));
    }
    return MakeTexture(GL_LUMINANCE, 4, HEIGHT, luminance);
}

// Across the sweep, s from 0 to 1: a narrow bright core in a wide soft band, nothing at either end.
GLuint MakeSweepTexture()
{
    constexpr int WIDTH = 64;
    std::vector<uint8_t> luminance(static_cast<size_t>(WIDTH * 4));
    for (int column = 0; column < WIDTH; column++) {
        float s = (static_cast<float>(column) + 0.5f) / WIDTH * 2.0f - 1.0f;
        float level = 0.45f * std::exp(-s * s / 0.12f) + 0.55f * std::exp(-s * s / 0.008f);
        if (column == 0 || column == WIDTH - 1)
            level = 0.0f;
        for (int row = 0; row < 4; row++)
            luminance[static_cast<size_t>(row * WIDTH + column)] = static_cast<uint8_t>(255.0f * level);
    }
    return MakeTexture(GL_LUMINANCE, WIDTH, 4, luminance);
}

// The hologram's light: across (s, repeating) fine scanlines, a bright row and a dark one; down (t, 0 to 1 over the
// letters' height, clamped) a scan bar, a bright line with a fading tail above it. Half the light, for the combiners
// to double.
GLuint MakeScanTexture()
{
    constexpr int WIDTH = 8;
    constexpr int HEIGHT = 64;
    std::vector<uint8_t> luminance(static_cast<size_t>(WIDTH * HEIGHT));
    for (int row = 0; row < HEIGHT; row++) {
        float t = (static_cast<float>(row) + 0.5f) / HEIGHT;
        float bar = t < 0.75f ? std::pow(t / 0.75f, 6.0f) * 0.5f : std::exp(-std::pow((t - 0.75f) / 0.03f, 2.0f));
        if (row == 0 || row == HEIGHT - 1)
            bar = 0.0f;
        for (int column = 0; column < WIDTH; column++) {
            float line = column < WIDTH / 2 ? 1.0f : 0.8f;
            luminance[static_cast<size_t>(row * WIDTH + column)] = static_cast<uint8_t>(255.0f * 0.5f * std::min(2.0f, line * (1.0f + 1.2f * bar)));
        }
    }
    GLuint texture = MakeTexture(GL_LUMINANCE, WIDTH, HEIGHT, luminance);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    return texture;
}

// --- The sparks

struct Spark {
    float target[2];  // its point of the letters
    float start[2];   // where it drifts in the dark until it sets out
    float drift[2];   // how it drifts there (pixels a second)
    float swirl;      // how far it turns about its point on the way (radians)
    float burst[2];   // its direction and speed when the letters break up (pixels a second)
    float twinkle;    // its own phase for the twinkle
    size_t line;      // its line, as an index into LINES
    float gatherStart;
    float gatherRate;  // 1 / (when it has settled - gatherStart)
};

std::vector<Spark> sparks;

// A point: its colour in bytes, half the bytes the GL copies a frame of what floats would take.
struct Vertex {
    float position[2];
    uint8_t colour[4];
};

uint8_t ColourByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// What one frame draws: the sparks' cores on the screen, and their glow in the glow target.
std::vector<Vertex> cores;
std::vector<Vertex> glows;

// Lays each line out, centring its letters on its centreY, and makes a spark at each of its letters' points, jittered
// a little: each starts somewhere in the dark around the middle of the screen (many of them on it, so the first frame
// already shows them), and sets out staggered along the line so its letters fill in from the left.
void MakeSparks()
{
    sparks.clear();
    std::minstd_rand random(1993);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (size_t index = 0; index < LINES.size(); index++) {
        const CreditLine &line = LINES[index];
        LineLayout &layout = layouts[index];
        float height = render::TechCapHeight(line.unit);
        float width = render::MeasureTechText(line.text, line.unit);
        layout.top = line.centreY - height / 2.0f;
        layout.lettersTop = layout.top;
        layout.lettersBottom = layout.top + height;
        layout.left = (SCREEN_WIDTH - width) / 2.0f;
        layout.right = layout.left + width;
        std::vector<render::TechTextPoint> points = render::FindTechTextPoints(SCREEN_WIDTH / 2.0f, layout.top, line.text, line.unit, line.sparkSpacing);
        double span = line.gatherEnd - line.gatherStart;
        for (const render::TechTextPoint &point : points) {
            Spark spark{};
            spark.target[0] = point.x + 0.6f * line.sparkSpacing * (unit(random) - 0.5f);
            spark.target[1] = point.y + 0.6f * line.sparkSpacing * (unit(random) - 0.5f);
            float angle = FULL_TURN * unit(random);
            float distance = 260.0f + 900.0f * unit(random);
            spark.start[0] = SCREEN_WIDTH / 2.0f + distance * std::cos(angle);
            spark.start[1] = SCREEN_HEIGHT / 2.0f + 0.7f * distance * std::sin(angle);
            float driftAngle = FULL_TURN * unit(random);
            spark.drift[0] = 12.0f * std::cos(driftAngle);
            spark.drift[1] = 12.0f * std::sin(driftAngle) - 6.0f;
            spark.swirl = (unit(random) < 0.5f ? -1.0f : 1.0f) * (1.2f + 1.8f * unit(random));
            float outward = std::atan2(spark.target[1] - line.centreY * 0.3f - SCREEN_HEIGHT * 0.35f, spark.target[0] - SCREEN_WIDTH / 2.0f);
            float spread = outward + 1.1f * (unit(random) - 0.5f);
            float speed = 250.0f + 1100.0f * unit(random) * unit(random);
            spark.burst[0] = speed * std::cos(spread);
            spark.burst[1] = speed * std::sin(spread) - 80.0f;
            spark.twinkle = FULL_TURN * unit(random);
            spark.line = index;
            double gatherStart = line.gatherStart + 0.4 * span * point.along + 0.15 * span * unit(random);
            double gatherEnd = line.gatherEnd - 0.12 * span * unit(random);
            spark.gatherStart = static_cast<float>(gatherStart);
            spark.gatherRate = static_cast<float>(1.0 / (gatherEnd - gatherStart));
            sparks.push_back(spark);
        }
    }
}

// The burst's drag: how far a spark has gone, in seconds of its first speed, drift seconds after the burst.
constexpr float BURST_DRAG = 1.3f;

float BurstTravel(float drift)
{
    return (1.0f - std::exp(-BURST_DRAG * drift)) / BURST_DRAG;
}

// sin(angle), within a thousandth, for angles from -pi to pi: the sparks' per-frame work calls it thousands of times,
// where the C library's is far slower on the console.
float QuickSine(float angle)
{
    constexpr float PI = std::numbers::pi_v<float>;
    float rough = 4.0f / PI * angle - 4.0f / (PI * PI) * angle * std::fabs(angle);
    return 0.225f * (rough * std::fabs(rough) - rough) + rough;
}

// angle brought into -pi to pi.
float WrapAngle(float angle)
{
    float turns = angle / FULL_TURN;
    return angle - FULL_TURN * static_cast<float>(static_cast<int>(turns + (turns >= 0.0f ? 0.5f : -0.5f)));
}

// What PlaceSparks works out once a frame rather than for each spark.
struct FrameLight {
    float seconds;
    float drift;    // seconds since the burst, 0 before it
    float travel;   // BurstTravel(drift)
    float slowed;   // what is left of the burst speed
    float falling;  // the fall's speed
    float fade;     // in from black at the start, out after the burst
    float heat;
    float flash;    // the burst's white
    bool sweeping;
    float sweepX;
    std::array<float, LINES.size()> letters;
};

// Where spark is, settled of the way from where it waited to its point.
void PlaceSpark(const Spark &spark, const FrameLight &frame, float settled, float &x, float &y)
{
    x = spark.target[0];
    y = spark.target[1];
    if (settled < 1.0f) {
        // On the way in, the spark circles its point, the circle closing as it arrives.
        float waited = std::min(frame.seconds, spark.gatherStart);
        float left = 1.0f - settled;
        float offsetX = (spark.start[0] + spark.drift[0] * waited - spark.target[0]) * left;
        float offsetY = (spark.start[1] + spark.drift[1] * waited - spark.target[1]) * left;
        float turn = WrapAngle(spark.swirl * left);
        float cosine = QuickSine(WrapAngle(turn + FULL_TURN / 4.0f));
        float sine = QuickSine(turn);
        x += offsetX * cosine - offsetY * sine;
        y += offsetX * sine + offsetY * cosine;
    }
    if (frame.drift > 0.0f) {
        x += spark.burst[0] * frame.travel;
        y += spark.burst[1] * frame.travel + 70.0f * frame.drift * frame.drift;
    }
}

// Each spark's core and glow at seconds; during the burst each core leaves a fading copy behind it, a streak.
void PlaceSparks(double seconds)
{
    cores.clear();
    glows.clear();
    FrameLight frame{};
    frame.seconds = static_cast<float>(seconds);
    frame.drift = static_cast<float>(std::max(0.0, seconds - BURST_START));
    frame.travel = BurstTravel(frame.drift);
    // The streak's copies are set back along the spark's velocity (its burst speed slowed by the drag, and the fall).
    frame.slowed = std::exp(-BURST_DRAG * frame.drift);
    frame.falling = 140.0f * frame.drift;
    // The demo's first frames fade the sparks in from black over half a second, so they do not pop on.
    frame.fade = Ease(seconds, 0.0, 0.5) * (1.0f - SettleShare(seconds, BURST_START + 0.5, BURST_END));
    frame.heat = Heat(seconds);
    frame.flash = frame.drift > 0.0f ? 0.6f * std::exp(-frame.drift * 3.0f) : 0.0f;
    frame.sweeping = seconds > SWEEP_START && seconds < SWEEP_END;
    frame.sweepX = SweepX(seconds) + SWEEP_SLANT * LINES[FLARE_LINE].centreY;
    for (size_t index = 0; index < LINES.size(); index++)
        frame.letters[index] = LettersShown(LINES[index], seconds);
    constexpr std::array TRAIL_DELAYS = {0.0f, 0.045f};
    constexpr std::array TRAIL_BRIGHTNESS = {1.0f, 0.4f};
    size_t trailCopies = frame.drift > 0.0f ? TRAIL_DELAYS.size() : 1;
    float twinklePhase = WrapAngle(frame.seconds * 5.0f);
    for (const Spark &spark : sparks) {
        const CreditLine &line = LINES[spark.line];
        bool waiting = frame.seconds < spark.gatherStart;
        float share = std::clamp((frame.seconds - spark.gatherStart) * spark.gatherRate, 0.0f, 1.0f);
        float settled = 1.0f - (1.0f - share) * (1.0f - share) * (1.0f - share);
        // Dim while drifting in the dark, brightening as it flies in; once the letters are lit, their sparks fade back
        // to glints that twinkle over them; the burst throws them all out at full brightness.
        float letters = frame.letters[spark.line];
        float travelling = waiting ? 0.6f : 0.5f + 0.5f * settled;
        float twinkle = 0.5f + 0.5f * QuickSine(WrapAngle(twinklePhase + spark.twinkle));
        // A glint over the lit letters, from one spark in eight: the twinkle to the 16th, now and then a short flash.
        float glint = spark.twinkle < FULL_TURN / 8.0f ? twinkle * twinkle : 0.0f;
        glint *= glint;
        glint *= glint;
        glint *= glint;
        float core = frame.drift > 0.0f ? 1.0f : travelling * (1.0f - letters) + 0.6f * letters * glint;
        // The sweep's band of light: a bell across it, as the letters' sweep texture.
        float sweep = 0.0f;
        if (frame.sweeping) {
            float across = (spark.target[0] + SWEEP_SLANT * spark.target[1] - frame.sweepX) / (1.6f * SWEEP_WIDTH);
            float inside = std::max(0.0f, 1.0f - across * across);
            sweep = inside * inside;
        }
        float white = std::min(1.0f, 0.35f * core + frame.heat + frame.flash + sweep);
        float brightness = core * frame.fade;
        std::array<float, 3> colour{};
        for (size_t channel = 0; channel < 3; channel++)
            colour[channel] = brightness * (line.colour[channel] + (1.0f - line.colour[channel]) * white);
        float x = 0.0f;
        float y = 0.0f;
        PlaceSpark(spark, frame, settled, x, y);
        // A core too faint to see (the lit letters' sparks between glints) is left out.
        for (size_t copy = 0; copy < trailCopies && brightness > 0.004f; copy++) {
            Vertex vertex{};
            vertex.position[0] = x - spark.burst[0] * frame.slowed * TRAIL_DELAYS[copy];
            vertex.position[1] = y - (spark.burst[1] * frame.slowed + frame.falling) * TRAIL_DELAYS[copy];
            for (size_t channel = 0; channel < 3; channel++)
                vertex.colour[channel] = ColourByte(colour[channel] * TRAIL_BRIGHTNESS[copy]);
            vertex.colour[3] = 255;
            cores.push_back(vertex);
        }
        // The glow: steady while the spark travels, a little stronger in the sweep and the burst.
        // Fainter under its line's lit letters, which keep their own colour crisp.
        float glow = frame.fade * (waiting ? 0.4f : 0.55f + 0.45f * settled) * (1.0f - 0.6f * letters) *
                     (1.0f + 1.5f * sweep + 0.5f * frame.heat);
        Vertex halo{};
        halo.position[0] = x;
        halo.position[1] = y;
        for (size_t channel = 0; channel < 3; channel++)
            halo.colour[channel] = ColourByte(0.05f * GLOW_LEVEL * glow * (line.colour[channel] + 0.4f * white));
        halo.colour[3] = 255;
        glows.push_back(halo);
    }
}

void DrawPoints(const std::vector<Vertex> &vertices, float pointSize)
{
    if (vertices.empty())
        return;
    glPointSize(pointSize);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(2, GL_FLOAT, sizeof(Vertex), vertices.data()->position);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(Vertex), vertices.data()->colour);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(vertices.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
}

// Point sprites of dotTexture at fixed sizes on the screen (no shrinking with distance), added.
void BeginSprites()
{
    const GLfloat noAttenuation[3] = {1.0f, 0.0f, 0.0f};
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, dotTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glTexEnvi(GL_POINT_SPRITE, GL_COORD_REPLACE, GL_TRUE);
    glEnable(GL_POINT_SPRITE);
    glPointParameterfv(GL_POINT_DISTANCE_ATTENUATION, noAttenuation);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
}

void EndSprites()
{
    glDisable(GL_BLEND);
    glDisable(GL_POINT_SPRITE);
    glTexEnvi(GL_POINT_SPRITE, GL_COORD_REPLACE, GL_FALSE);
    glDisable(GL_TEXTURE_2D);
}

// --- The HUD: corner brackets closing in round each line and a thin line drawn out under it

// A rectangle of plain colour (added), from x0, y0 to x1, y1.
void BatchBar(float x0, float y0, float x1, float y1)
{
    glVertex2f(x0, y0);
    glVertex2f(x0, y1);
    glVertex2f(x1, y1);
    glVertex2f(x1, y0);
}

// The HUD of every line shown, its lines thickness pixels thick, colour times level; in the glow target thicker and
// fainter, as their glow.
void DrawHud(double seconds, float thickness, float level)
{
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBegin(GL_QUADS);
    for (size_t index = 0; index < LINES.size(); index++) {
        const CreditLine &line = LINES[index];
        const LineLayout &layout = layouts[index];
        float shown = LettersShown(line, seconds);
        if (shown <= 0.0f)
            continue;
        float closing = Ease(seconds, line.gatherEnd - 0.7, line.gatherEnd + 0.2);
        float flicker = 1.0f - 0.7f * Glitch(line, seconds) * Noise(static_cast<int>(index), static_cast<int>(seconds * 24.0));
        float strength = level * shown * flicker;
        glColor4f(line.colour[0], line.colour[1], line.colour[2], 0.8f * strength);
        // The brackets close in from 40 pixels out.
        float out = 28.0f + 40.0f * (1.0f - closing);
        float left = layout.left - out;
        float right = layout.right + out;
        float top = layout.lettersTop - 0.5f * out;
        float bottom = layout.lettersBottom + 0.5f * out;
        constexpr float ARM = 16.0f;
        for (int corner = 0; corner < 4; corner++) {
            float x = corner % 2 == 0 ? left : right;
            float y = corner < 2 ? top : bottom;
            float across = corner % 2 == 0 ? ARM : -ARM;
            float down = corner < 2 ? ARM : -ARM;
            BatchBar(x, y - thickness / 2.0f, x + across, y + thickness / 2.0f);
            BatchBar(x - thickness / 2.0f, y + (corner < 2 ? thickness / 2.0f : -thickness / 2.0f), x + thickness / 2.0f, y + down);
        }
        // The line under the letters, drawn out from the middle.
        float drawn = Ease(seconds, line.gatherEnd - 0.4, line.gatherEnd + 0.5);
        float half = (layout.right - layout.left) / 2.0f * drawn;
        float underY = layout.lettersBottom + 18.0f;
        glColor4f(line.colour[0], line.colour[1], line.colour[2], 0.55f * strength);
        BatchBar(SCREEN_WIDTH / 2.0f - half, underY - thickness * 0.35f, SCREEN_WIDTH / 2.0f + half, underY + thickness * 0.35f);
        // A pulse of light running along it, left to right, every 1.8 seconds.
        if (drawn >= 1.0f) {
            float along = std::fmod(static_cast<float>(seconds) / 1.8f + 0.37f * static_cast<float>(index), 1.0f);
            float x = layout.left + (layout.right - layout.left) * along;
            glColor4f(0.5f + 0.5f * line.colour[0], 0.5f + 0.5f * line.colour[1], 0.5f + 0.5f * line.colour[2], 0.8f * strength);
            BatchBar(x - 18.0f, underY - thickness * 0.5f, x + 18.0f, underY + thickness * 0.5f);
        }
    }
    glEnd();
    glDisable(GL_BLEND);
}

// --- The soft light, in the glow target (drawn in screen pixels, a scale away)

// texture stretched over the box centred on x, y, half width by half height, in colour (added).
void DrawSoftQuad(GLuint texture, float x, float y, float halfWidth, float halfHeight, float red, float green, float blue)
{
    if (red + green + blue <= 0.0f)
        return;
    glBindTexture(GL_TEXTURE_2D, texture);
    glColor4f(red, green, blue, 1.0f);
    render::DrawTexturedQuad(x - halfWidth, y - halfHeight, x + halfWidth, y + halfHeight, 0.0f, 0.0f, 1.0f, 1.0f);
}

// DrawSoftQuad in the glow target, GLOW_LEVEL times brighter.
void DrawGlowQuad(GLuint texture, float x, float y, float halfWidth, float halfHeight, float red, float green, float blue)
{
    DrawSoftQuad(texture, x, y, halfWidth, halfHeight, red * GLOW_LEVEL, green * GLOW_LEVEL, blue * GLOW_LEVEL);
}

// A deep-blue light behind the letters while they stand, for depth.
void DrawBackdropGlow(double seconds)
{
    float level = 0.2f * SettleShare(seconds, 0.0, 5.0) * (1.0f - SettleShare(seconds, BURST_START, BURST_END - 0.6)) + 0.12f * Heat(seconds);
    DrawGlowQuad(dotTexture, SCREEN_WIDTH / 2.0f, 352.0f, 820.0f, 380.0f, 0.12f * level, 0.2f * level, 0.5f * level);
}

// The letters' halo: the tech font's glow, in each line's colour, as strong as its letters show.
void DrawLetterHalos(double seconds)
{
    glBindTexture(GL_TEXTURE_2D, render::GetTechFontTexture(true));
    float heat = Heat(seconds);
    for (size_t index = 0; index < LINES.size(); index++) {
        const CreditLine &line = LINES[index];
        float shown = LettersShown(line, seconds) * (0.2f + 0.3f * heat);
        if (shown <= 0.0f)
            continue;
        float level = 0.5f * GLOW_LEVEL * shown;
        glColor4f(level * (line.colour[0] + 0.5f * heat), level * (line.colour[1] + 0.5f * heat), level * (line.colour[2] + 0.5f * heat), 1.0f);
        render::SendTechTextQuads(SCREEN_WIDTH / 2.0f, layouts[index].top, line.text, line.unit);
    }
}

// How strong the flare is at seconds: while the sweep crosses the flare line's letters.
float FlareStrength(double seconds)
{
    if (seconds <= SWEEP_START || seconds >= SWEEP_END)
        return 0.0f;
    const LineLayout &layout = layouts[FLARE_LINE];
    float x = SweepX(seconds);
    float inside = std::min(x - layout.left, layout.right - x);
    return std::clamp(0.5f + inside / 120.0f, 0.0f, 1.0f);
}

// The lens flare's soft parts: a long horizontal streak and a halo at the sweep's head, and ghosts strung through the
// screen's middle on the far side.
void DrawFlareGlow(double seconds)
{
    float strength = FlareStrength(seconds);
    if (strength <= 0.0f)
        return;
    float x = SweepX(seconds);
    float y = LINES[FLARE_LINE].centreY;
    DrawGlowQuad(dotTexture, x, y, 760.0f, 22.0f, 0.5f * strength, 0.45f * strength, 0.38f * strength);
    DrawGlowQuad(dotTexture, x, y, 200.0f, 200.0f, 0.22f * strength, 0.17f * strength, 0.1f * strength);
    struct Ghost {
        float along;
        float radius;
        float colour[3];
    };
    constexpr std::array GHOSTS = {
        Ghost{0.45f, 40.0f, {0.02f, 0.05f, 0.035f}},
        Ghost{1.3f, 24.0f, {0.05f, 0.03f, 0.01f}},
        Ghost{1.7f, 80.0f, {0.015f, 0.025f, 0.055f}},
    };
    for (const Ghost &ghost : GHOSTS) {
        float ghostX = x + (SCREEN_WIDTH / 2.0f - x) * 2.0f * ghost.along;
        float ghostY = y + (SCREEN_HEIGHT / 2.0f - y) * 2.0f * ghost.along;
        DrawGlowQuad(ghostTexture, ghostX, ghostY, ghost.radius, ghost.radius, ghost.colour[0] * strength, ghost.colour[1] * strength,
                     ghost.colour[2] * strength);
    }
}

// The burst's flash and the shockwave running out from it.
void DrawBurstGlow(double seconds)
{
    auto drift = static_cast<float>(seconds - BURST_START);
    if (drift < -0.6f || drift > 1.6f)
        return;
    float flash = drift < 0.0f ? 0.3f * Ease(seconds, BURST_START - 0.6, BURST_START) : 0.3f + 0.7f * std::exp(-drift * 5.0f);
    flash *= drift < 0.0f ? 1.0f : std::exp(-drift * 4.0f);
    DrawGlowQuad(dotTexture, SCREEN_WIDTH / 2.0f, 352.0f, 700.0f, 300.0f, 0.3f * flash, 0.27f * flash, 0.24f * flash);
    if (drift <= 0.0f)
        return;
    float radius = 1100.0f * (1.0f - std::exp(-drift * 2.4f));
    float fade = std::pow(std::max(0.0f, 1.0f - drift / 1.1f), 2.0f);
    DrawGlowQuad(ringTexture, SCREEN_WIDTH / 2.0f, 352.0f, radius, radius * 0.55f, 0.16f * fade, 0.17f * fade, 0.2f * fade);
}

// Everything soft added up in the glow target, then copied small into the first ray target and blurred out from the
// middle; returns the rays' texture.
GLuint DrawGlowTarget(double seconds)
{
    render::BeginRenderTarget(glowTarget);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    // Screen pixels: the target's rows from the screen's top (as texture coordinates run).
    glScalef(1.0f / SCREEN_WIDTH, 1.0f / SCREEN_HEIGHT, 1.0f);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawBackdropGlow(seconds);
    DrawLetterHalos(seconds);
    DrawFlareGlow(seconds);
    DrawBurstGlow(seconds);
    DrawHud(seconds, 6.0f, 0.2f * GLOW_LEVEL);
    BeginSprites();
    DrawPoints(glows, 30.0f * GLOW_SCALE);
    EndSprites();
    // The rays: the glow, its brightest parts most, streamed out from the letters' middle.
    render::BeginRenderTarget(rayTargets[0]);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, glowTarget.texture);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    render::DrawTexturedQuad(0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_DST_COLOR, GL_ZERO);
    render::DrawTexturedQuad(0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f);
    glDisable(GL_BLEND);
    return render::BlurRadially(rayTargets, 0.5f, 352.0f / SCREEN_HEIGHT, RAY_STEP);
}

// The glow and the rays put on the screen in one pass: each times its strength (up to 4), then through a soft
// shoulder, x + x (1 - x), so faint light is lifted and bright light rolls off instead of clipping; added.
void DrawGlowOnScreen(GLuint rays, float glowStrength, float rayStrength)
{
    const GLfloat glowGain[4] = {glowStrength / 4.0f, glowStrength / 4.0f, glowStrength / 4.0f, 1.0f};
    const GLfloat rayGain[4] = {rayStrength / 4.0f, rayStrength / 4.0f, rayStrength / 4.0f, 1.0f};
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, rays);
    glEnable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, glowTarget.texture);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, glowGain);
    glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, rayGain);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_FOUR_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, GL_SPARE0_NV, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_D_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);
    constexpr float CORNERS[4][2] = {{0.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : CORNERS) {
        glMultiTexCoord2f(GL_TEXTURE0, corner[0], corner[1]);
        glMultiTexCoord2f(GL_TEXTURE1, corner[0], corner[1]);
        glVertex2f(corner[0] * SCREEN_WIDTH, corner[1] * SCREEN_HEIGHT);
    }
    glEnd();
    glDisable(GL_BLEND);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
}

// --- The letters, on the screen

// texture on unit with its coordinates made from the screen position: s = across . (x, y, 0, 1), t = down . (...).
void BindGeneratedTexture(GLenum unit, GLuint texture, const GLfloat across[4], const GLfloat down[4])
{
    glActiveTexture(unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    glEnable(GL_TEXTURE_2D);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, across);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, down);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
}

void UnbindGeneratedTexture(GLenum unit)
{
    glActiveTexture(unit);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_2D);
}

// Each line's letters as a hologram, blended over the glow (their strokes keep their own colour, crisp): in the register
// combiners, the inner gradient times the fill colour plus the edge line times the edge colour, then times the
// scanlines and scan bar (stored halved: the stage doubles), plus the sweep's band times the primary colour (halved
// too); the letters' coverage times the primary alpha (how much they show) is the alpha. Units 0 to 3: the letters, the
// gradient, the sweep, the scanlines.
void BeginHologram(double seconds)
{
    bool sweeping = seconds > SWEEP_START && seconds < SWEEP_END;
    float sweepX = sweeping ? SweepX(seconds) : -10000.0f;
    const GLfloat sweepAcross[4] = {1.0f / (4.0f * SWEEP_WIDTH), SWEEP_SLANT / (4.0f * SWEEP_WIDTH), 0.0f,
                                    0.5f - (sweepX + SWEEP_SLANT * LINES[FLARE_LINE].centreY) / (4.0f * SWEEP_WIDTH)};
    const GLfloat middle[4] = {0.0f, 0.0f, 0.0f, 0.5f};
    BindGeneratedTexture(GL_TEXTURE2, sweepTexture, sweepAcross, middle);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, render::GetTechFontTexture(false));
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_REGISTER_COMBINERS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 2);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_A_NV, GL_TEXTURE1_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER0_NV, GL_RGB, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER0_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_B_NV, GL_TEXTURE3_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_C_NV, GL_TEXTURE2_ARB, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerInputNV(GL_COMBINER1_NV, GL_RGB, GL_VARIABLE_D_NV, GL_PRIMARY_COLOR_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // The alpha passed through the second stage unchanged (its defaults would write over it).
    glCombinerInputNV(GL_COMBINER1_NV, GL_ALPHA, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glCombinerInputNV(GL_COMBINER1_NV, GL_ALPHA, GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_INVERT_NV, GL_ALPHA);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_ZERO, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_SPARE0_NV, GL_UNSIGNED_IDENTITY_NV, GL_ALPHA);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void EndHologram()
{
    glDisable(GL_BLEND);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_SCISSOR_TEST);
    UnbindGeneratedTexture(GL_TEXTURE3);
    UnbindGeneratedTexture(GL_TEXTURE2);
    UnbindGeneratedTexture(GL_TEXTURE1);
    glActiveTexture(GL_TEXTURE0);
    glDisable(GL_TEXTURE_2D);
}

// How many bands a glitching line is cut into, each shifted sideways on its own.
constexpr int GLITCH_BANDS = 7;

void DrawLetters(double seconds)
{
    float heat = Heat(seconds);
    bool sweeping = seconds > SWEEP_START && seconds < SWEEP_END;
    BeginHologram(seconds);
    // The glitches change 24 times a second.
    int glitchFrame = static_cast<int>(seconds * 24.0);
    for (size_t index = 0; index < LINES.size(); index++) {
        const CreditLine &line = LINES[index];
        const LineLayout &layout = layouts[index];
        float shown = LettersShown(line, seconds);
        if (shown <= 0.0f)
            continue;
        float height = layout.lettersBottom - layout.lettersTop;
        // The gradient from the letters' top to their bottom.
        const GLfloat across[4] = {0.0f, 0.0f, 0.0f, 0.5f};
        const GLfloat down[4] = {0.0f, 1.0f / height, 0.0f, -layout.lettersTop / height};
        BindGeneratedTexture(GL_TEXTURE1, gradientTexture, across, down);
        // The scanlines 3 pixels apart, drifting down; the scan bar running down the letters every 2.2 seconds.
        auto time = static_cast<float>(seconds);
        float barY = layout.lettersTop - 0.4f * height + std::fmod(time / 2.2f + 0.3f * static_cast<float>(index), 1.0f) * 1.8f * height;
        const GLfloat scanlines[4] = {0.0f, 1.0f / 3.0f, 0.0f, -time * 2.0f};
        const GLfloat bar[4] = {0.0f, 0.75f / (1.3f * height), 0.0f, 0.75f - 0.75f * barY / (1.3f * height)};
        BindGeneratedTexture(GL_TEXTURE3, scanTexture, scanlines, bar);
        glActiveTexture(GL_TEXTURE0);
        GLfloat fill[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        GLfloat edge[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        for (size_t channel = 0; channel < 3; channel++) {
            fill[channel] = 0.92f * line.colour[channel] + (0.9f - 0.92f * line.colour[channel]) * heat;
            float bright = line.colour[channel] + (1.0f - line.colour[channel]) * 0.15f;
            edge[channel] = bright + (1.0f - bright) * heat;
        }
        glCombinerParameterfvNV(GL_CONSTANT_COLOR0_NV, fill);
        glCombinerParameterfvNV(GL_CONSTANT_COLOR1_NV, edge);
        float light = sweeping ? 0.45f : 0.0f;
        float glitch = Glitch(line, seconds);
        if (glitch < 0.02f) {
            glDisable(GL_SCISSOR_TEST);
            glColor4f(light, light * 0.95f, light * 0.9f, shown);
            render::SendTechTextQuads(SCREEN_WIDTH / 2.0f, layout.top, line.text, line.unit);
            continue;
        }
        // Glitching: the line cut into bands, each shifted, flickering, now and then dropped, more the harder it glitches.
        glEnable(GL_SCISSOR_TEST);
        float bandTop = layout.lettersTop - 0.3f * height;
        float bandHeight = 1.6f * height / GLITCH_BANDS;
        for (int band = 0; band < GLITCH_BANDS; band++) {
            int seed = band + 31 * static_cast<int>(index);
            if (Noise(seed, glitchFrame * 3) < 0.35f * glitch)
                continue;
            float shift = (Noise(seed, glitchFrame * 3 + 1) - 0.5f) * 90.0f * glitch * glitch;
            float flicker = 1.0f - 0.6f * glitch * Noise(seed, glitchFrame * 3 + 2);
            float y = bandTop + bandHeight * static_cast<float>(band);
            glScissor(0, static_cast<GLint>(SCREEN_HEIGHT - y - bandHeight), static_cast<GLsizei>(SCREEN_WIDTH), static_cast<GLsizei>(bandHeight + 1.0f));
            glColor4f(light, light * 0.95f, light * 0.9f, shown * flicker);
            render::SendTechTextQuads(SCREEN_WIDTH / 2.0f + shift, layout.top, line.text, line.unit);
        }
    }
    EndHologram();
}

// The flare's glint on the screen at the sweep's head: a small hot core and a four-pointed star.
void DrawFlareGlint(double seconds)
{
    float strength = FlareStrength(seconds);
    if (strength <= 0.0f)
        return;
    float x = SweepX(seconds);
    float y = LINES[FLARE_LINE].centreY;
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    DrawSoftQuad(dotTexture, x, y, 180.0f, 3.0f, strength, strength, strength);
    DrawSoftQuad(dotTexture, x, y, 3.0f, 70.0f, 0.8f * strength, 0.85f * strength, strength);
    DrawSoftQuad(dotTexture, x, y, 18.0f, 18.0f, strength, strength * 0.97f, strength * 0.9f);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
}

}  // namespace

namespace parts {

void StartRemasterCredit()
{
    render::MakeTechFont();
    MakeSparks();
    dotTexture = render::MakeSoftDotTexture(64);
    ghostTexture = MakeRingTexture(0.05f, 0.3f);
    ringTexture = MakeRingTexture(0.08f, 0.0f);
    gradientTexture = MakeGradientTexture();
    sweepTexture = MakeSweepTexture();
    scanTexture = MakeScanTexture();
    glowTarget = render::CreateRenderTarget(GLOW_WIDTH, GLOW_HEIGHT);
    for (render::RenderTarget &target : rayTargets)
        target = render::CreateRenderTarget(RAY_WIDTH, RAY_HEIGHT);
    // One frame drawn now, before the music starts (ALKU clears it): every texture and target's first use, which
    // would otherwise hold up the first frames.
    DrawRemasterCredit(SWEEP_START + 1.0);
}

void DrawRemasterCredit(double seconds)
{
    if (seconds >= BURST_END || sparks.empty())
        return;
    PlaceSparks(seconds);
    bool soft = glowTarget.framebuffer != 0 && rayTargets[0].framebuffer != 0 && rayTargets[1].framebuffer != 0;
    if (soft) {
        GLuint rays = DrawGlowTarget(seconds);
        render::BeginScreenSpace();
        float burst = seconds > BURST_START ? std::exp(-static_cast<float>(seconds - BURST_START) * 1.5f) : 0.0f;
        // The rays are made from the glow squared: GLOW_LEVEL squared too bright.
        DrawGlowOnScreen(rays, 2.0f / GLOW_LEVEL, (0.5f + 0.8f * (Heat(seconds) + burst)) / (GLOW_LEVEL * GLOW_LEVEL));
    } else {
        render::BeginScreenSpace();
    }
    DrawLetters(seconds);
    DrawHud(seconds, 2.0f, 1.0f);
    BeginSprites();
    DrawPoints(cores, 7.0f);
    EndSprites();
    DrawFlareGlint(seconds);
}

void StopRemasterCredit()
{
    sparks.clear();
    cores.clear();
    glows.clear();
    const std::array textures = {dotTexture, ghostTexture, ringTexture, gradientTexture, sweepTexture, scanTexture};
    glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
    dotTexture = 0;
    ghostTexture = 0;
    ringTexture = 0;
    gradientTexture = 0;
    sweepTexture = 0;
    scanTexture = 0;
    render::FreeRenderTarget(glowTarget);
    for (render::RenderTarget &target : rayTargets)
        render::FreeRenderTarget(target);
    render::FreeTechFont();
}

}  // namespace parts
