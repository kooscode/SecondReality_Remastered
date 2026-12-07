// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// 3DSINFLD remastered: the flight over the sine field. The 1993 part (PSI's COMAN, the port's sinfld.cpp) casts rays
// through a landscape whose height is the sum of two waves (COMAN_W1.BIN along one axis of the field, COMAN_W2.BIN along
// another 62 degrees from it), coloured from deep purple in the valleys to bright blue on the crests; the camera flies
// forward four ray steps a tick, swaying from side to side, while ripples roll with it. The landscape rises into view
// from the bottom of the screen and sinks out of it at the end.
//
// Here it is a real mesh, anchored to the ground so each point keeps its height as the camera flies and turns: nested
// grids around the camera, each twice as coarse as the one inside it, fine enough that the dunes stay round, their
// heights read from the same waves. The camera chases along a weaving path low over the land, banking into its turns
// and swooping between wide views high over the crests and dives skimming the dunes. The land is matte under deep
// space (scene/nebula_sky.hpp): coloured by height from the 1993 palette (its crests a saturated blue, never white) and
// lit per pixel in the register combiners by a moon high overhead and the nebula's violet; the surface's normal is the
// sum of the two waves' slopes (each a texture along its own axis of the ground), drifting wind ripples and a fine
// rocky relief (tiling normal maps). Its crests glow along the ripples, mist lies in the valleys, glowing motes streak
// past, it fades into the haze of the horizon under a warm banded planet low ahead, and the bright parts bloom. The
// rise and fall and the flight's speed are the 1993 part's (at 70 percent), measured on it (the port's headless build);
// the sky stays while the land rises into it and sinks away.

#include <GL/gl.h>
#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <utility>
#include <vector>
#include <xodk.hpp>

#include "demo/data_files.hpp"
#include "demo/preparation.hpp"
#include "parts/parts.hpp"
#include "render/compressed_texture.hpp"
#include "render/frame_handover.hpp"
#include "render/noise.hpp"
#include "render/scatter_random.hpp"
#include "render/sprites.hpp"
#include "scene/bloom.hpp"
#include "scene/nebula_sky.hpp"

namespace {

using xodk::math::Vector3;

constexpr int SCREEN_WIDTH = 1280;
constexpr int SCREEN_HEIGHT = 720;
constexpr float PI = std::numbers::pi_v<float>;

// --- The 1993 script

// Seconds into the part. The camera starts flying at FLIGHT_START. The picture starts RISE_ROWS rows (of the 1993
// screen's 200) below its place and rises a row a tick from RISE_START. The 1993 picture sank again at the end; here the
// whole screen dissolves into JPLOGO's storm instead over the part's last DISSOLVE_SECONDS, ending as JPLOGO starts, so
// its picture drops into the storm (the user's wish).
constexpr double FLIGHT_START = 0.342;
constexpr double RISE_START = 0.04;
constexpr double RISE_ROWS = 160.0;
constexpr double DISSOLVE_SECONDS = 0.8;
constexpr double JELLY_AHEAD_SECONDS = 8.0;  // when JPLOGO's start is queued (QueueJellyStart)

// How bright the sky is as the picture rises at the start (0 to 1, eased).
float RisingLight(double seconds)
{
    auto light = static_cast<float>(std::clamp((seconds - RISE_START) * demo::VGA_HZ / RISE_ROWS, 0.0, 1.0));
    return light * light * (3.0f - 2.0f * light);
}

// How far down the picture is, in the 1993 screen's rows.
double LoweredRows(double seconds)
{
    return std::clamp(RISE_ROWS - (seconds - RISE_START) * demo::VGA_HZ, 0.0, RISE_ROWS);
}

// --- The waves

// The field's height is the sum of two waves, each 32768 samples over a turn, read at byte offsets as the 1993 part
// did (two bytes a sample). The second wave runs along an axis 62 degrees from the first (COMAN's rotation by 177 of
// 1024 for its second coordinate).
constexpr int WAVE_SAMPLES = 32768;
constexpr float FIELD_SPAN = 2.0f * WAVE_SAMPLES;
constexpr float SECOND_AXIS_ANGLE = 177.0f / 1024.0f * 2.0f * PI;
// A height unit is as tall as HEIGHT_SCALE bytes are long: the 1993 rays climbed 1/25.6 of a unit a row at each 160-byte
// step, its screen rows 1.2 times as tall as wide (15.36); half again as tall here, for deeper valleys and higher peaks
// (the user's wish).
constexpr float HEIGHT_SCALE = 23.0f;
// The fine relief's normal map covers DETAIL_TILE bytes of ground.
constexpr float DETAIL_TILE = 1024.0f;
// The ripples' normal map covers RIPPLE_TILE bytes of ground, a whole number of times a wave's turn.
constexpr float RIPPLE_TILE = 4096.0f;

// The two waves and their slopes (a sample's change per byte), with the first sample again at the end.
std::vector<float> firstWave;
std::vector<float> secondWave;
std::vector<float> firstSlope;
std::vector<float> secondSlope;

bool LoadWave(const char *name, std::vector<float> &wave, std::vector<float> &slope)
{
    const std::vector<uint8_t> &file = demo::LoadDataFile(name);
    if (file.size() < WAVE_SAMPLES * 2)
        return false;
    // The waves step in whole units: each sample is the average of the 49 around it, and the slope is taken over 96
    // samples either side (the shortest wave is over 2000 samples long), so the light runs smoothly over them.
    std::vector<float> raw(WAVE_SAMPLES);
    for (int sample = 0; sample < WAVE_SAMPLES; sample++) {
        int16_t value = 0;
        std::memcpy(&value, &file[static_cast<size_t>(sample) * 2], sizeof(value));
        raw[static_cast<size_t>(sample)] = value;
    }
    constexpr int smoothing = 24;
    wave.resize(WAVE_SAMPLES + 1);
    for (int sample = 0; sample < WAVE_SAMPLES; sample++) {
        float sum = 0.0f;
        for (int near = -smoothing; near <= smoothing; near++)
            sum += raw[static_cast<size_t>((sample + near) & (WAVE_SAMPLES - 1))];
        wave[static_cast<size_t>(sample)] = sum / (2 * smoothing + 1);
    }
    wave[WAVE_SAMPLES] = wave[0];
    constexpr int reach = 96;
    slope.resize(WAVE_SAMPLES + 1);
    for (int sample = 0; sample < WAVE_SAMPLES; sample++) {
        float ahead = wave[static_cast<size_t>((sample + reach) & (WAVE_SAMPLES - 1))];
        float behind = wave[static_cast<size_t>((sample - reach) & (WAVE_SAMPLES - 1))];
        slope[static_cast<size_t>(sample)] = (ahead - behind) / (4.0f * reach);
    }
    slope[WAVE_SAMPLES] = slope[0];
    return true;
}

// Where a byte offset (at least -2 x WAVE_BIAS) falls on a wave: the sample before it and how far on to the next.
// Rounded down through a positive whole number, which the processor converts fast.
constexpr int WAVE_BIAS = 8 * WAVE_SAMPLES;

struct WavePlace {
    size_t sample;
    float share;
};

WavePlace PlaceOnWave(float offset)
{
    float position = offset * 0.5f;
    int whole = static_cast<int>(position + WAVE_BIAS) - WAVE_BIAS;
    return WavePlace{static_cast<size_t>(whole & (WAVE_SAMPLES - 1)), position - static_cast<float>(whole)};
}

// A wave (or its slope) at a place, between its two nearest samples.
float ReadWave(const std::vector<float> &wave, WavePlace place)
{
    return wave[place.sample] + (wave[place.sample + 1] - wave[place.sample]) * place.share;
}

float ReadWave(const std::vector<float> &wave, float offset)
{
    return ReadWave(wave, PlaceOnWave(offset));
}

// The field's height (about -90 to 105) at a point given by its place along each wave's axis, in bytes.
float HeightAt(float first, float second)
{
    return ReadWave(firstWave, first) + ReadWave(secondWave, second);
}

// --- The sky

// Deep space over the land (scene/nebula_sky.hpp): a nebula in deep indigo and blue-teal with small violet patches (the
// user's wish: darker blues, less purple), its band rising from the horizon ahead across the sky, still (the camera only
// flies and turns under it). A planet hangs low over the horizon ahead, lit from the side; the horizon glows blue,
// brightest under the planet, and the land fades into the sky behind it.
constexpr int SKY_SEED = 40;
// The middle of the camera's weave, which the band and the planet are set round.
constexpr float AHEAD_HEADING = 0.42f;
// The planet: over heading PLANET_HEADING, its middle PLANET_ELEVATION above the horizon, PLANET_RADIUS across (all
// radians), lit from PLANET_LIGHT (x right, y up, z towards the viewer of its face).
constexpr float PLANET_HEADING = 0.30f;
constexpr float PLANET_ELEVATION = 0.075f;
constexpr float PLANET_RADIUS = 0.12f;
const Vector3 PLANET_LIGHT = xodk::math::Normalize(Vector3{-0.85f, 0.4f, 0.05f});
constexpr int PLANET_TEXELS = 256;
constexpr float PLANET_BRIGHTNESS = 0.45f;  // its face and glow, dimmed
// The horizon's glow and how fast it fades upwards (radians of elevation).
constexpr Vector3 HORIZON_GLOW = {0.05f, 0.05f, 0.16f};
constexpr float GLOW_FADE = 0.06f;
// The haze lies in a thin band along the horizon, HAZE_BAND radians either way, so the farthest land, the haze and the
// sky meet without a line; above and below it the nebula shows whole (the user's wish: no band cut off and smeared
// below the land's far edge).
constexpr float HAZE_BAND = 0.04f;
// The haze round the horizon (MakeHaze): the sky just above it, blurred along it, at HAZE_STEPS headings. It is looked
// up for every vertex of the land, so by a "diamond" angle, which needs a division rather than an arc tangent: 0 to 4
// round the horizon from straight ahead at heading 0 (z away) towards x, rising by the share of |x| + |z| turned
// through in each quarter.
constexpr int HAZE_STEPS = 64;
std::array<Vector3, HAZE_STEPS> hazeColours{};
// The sky behind the land, for its haze (MakeHaze): the sky's colour as the sky box shows it, blurred, at HAZE_STEPS
// headings and HAZE_DEPTHS elevations from the horizon down to HAZE_LOWEST radians, so the farthest land fades into
// the sky behind it however high the camera climbs (the user's wish: no land popping up at its far edge).
constexpr int HAZE_DEPTHS = 8;
constexpr float HAZE_LOWEST = -0.24f;
std::array<std::array<Vector3, HAZE_STEPS>, HAZE_DEPTHS> skyBehind{};

// The direction over heading at elevation (x right, y up, z towards the viewer at heading 0).
Vector3 DirectionOver(float heading, float elevation)
{
    return Vector3{std::sin(heading) * std::cos(elevation), std::sin(elevation), -std::cos(heading) * std::cos(elevation)};
}

// The planet's middle and the directions right and up across its face.
struct PlanetFrame {
    Vector3 middle;
    Vector3 right;
    Vector3 up;
};

PlanetFrame MakePlanetFrame()
{
    Vector3 middle = DirectionOver(PLANET_HEADING, PLANET_ELEVATION);
    Vector3 right{std::cos(PLANET_HEADING), 0.0f, std::sin(PLANET_HEADING)};
    return PlanetFrame{middle, right, xodk::math::Cross(right, middle)};
}

const PlanetFrame PLANET = MakePlanetFrame();

// The planet's colour (0 to 1 a channel) at x, y across its face (-1 to 1 each, its rim at distance 1), and how much of
// the texel it covers, for a face size texels across: a banded gas giant in rust, ochre and cream (the user's wish: warm,
// against the blue sky and land), its axis tilted, lit on its left, with a thin bright atmosphere at its rim and a faint
// glow on its night side.
Vector3 PlanetColour(float x, float y, float size, float &cover)
{
    float distance = std::sqrt(x * x + y * y);
    cover = std::clamp((1.0f - distance) * size * 0.5f, 0.0f, 1.0f);
    if (cover <= 0.0f)
        return Vector3{0.0f, 0.0f, 0.0f};
    Vector3 normal{x, y, std::sqrt(std::max(0.0f, 1.0f - distance * distance))};
    // The bands run round an axis tilted 22 degrees, rippled by noise on the sphere.
    constexpr float tilt = 0.38f;
    float latitude = normal.y * std::cos(tilt) + normal.x * std::sin(tilt);
    Vector3 turbulence = normal * 2.6f;
    float swirl = render::SpaceNoise(turbulence.x, turbulence.y, turbulence.z, 4, SKY_SEED + 61);
    float bands = 0.5f + 0.5f * std::sin(latitude * 11.0f + 2.5f * swirl);
    float fine = 0.5f + 0.5f * std::sin(latitude * 37.0f + 6.0f * swirl);
    Vector3 storms = normal * 7.0f;
    float mottle = render::SpaceNoise(storms.x, storms.y, storms.z, 3, SKY_SEED + 67);
    Vector3 rust{0.38f, 0.17f, 0.07f};
    Vector3 ochre{0.80f, 0.53f, 0.22f};
    Vector3 cream{0.96f, 0.86f, 0.64f};
    Vector3 surface = xodk::math::Lerp(rust, ochre, 0.25f + 0.5f * bands);
    surface = xodk::math::Lerp(surface, cream, 0.3f * fine * fine + 0.3f * std::max(0.0f, mottle - 0.55f));
    float facing = xodk::math::Dot(normal, PLANET_LIGHT);
    float lit = std::clamp((facing + 0.05f) / 0.35f, 0.0f, 1.0f);
    lit = lit * lit * (3.0f - 2.0f * lit) * (0.35f + 0.65f * std::max(facing, 0.0f));
    float edge = 1.0f - normal.z;
    float rim = edge * edge * edge * (0.12f + 0.88f * std::clamp((facing + 0.35f) / 0.7f, 0.0f, 1.0f));
    Vector3 atmosphere{1.0f, 0.72f, 0.42f};
    Vector3 night = surface * 0.12f + Vector3{0.03f, 0.02f, 0.03f};
    // Toned down (the user's wish: not too bright in the dark sky).
    return (surface * (1.4f * lit) + atmosphere * (0.9f * rim) + night) * PLANET_BRIGHTNESS;
}

// The diamond angle of the horizontal direction x, z (any length).
float DiamondAngle(float x, float z)
{
    float across = x;
    float away = -z;
    float sum = std::fabs(across) + std::fabs(away) + 1e-6f;
    if (across >= 0.0f)
        return away >= 0.0f ? across / sum : 1.0f - away / sum;
    return away < 0.0f ? 2.0f - across / sum : 3.0f + away / sum;
}

// The heading (radians) of a diamond angle.
float HeadingOfDiamond(float diamond)
{
    float quarter = std::floor(diamond);
    float share = diamond - quarter;
    return quarter * 0.5f * PI + std::atan2(share, 1.0f - share);
}

// The haze along the horizontal direction x, z (any length).
Vector3 HazeAlong(float x, float z)
{
    float step = DiamondAngle(x, z) * (HAZE_STEPS / 4.0f);
    auto first = static_cast<int>(step);
    float share = step - static_cast<float>(first);
    const Vector3 &before = hazeColours[static_cast<size_t>(first % HAZE_STEPS)];
    const Vector3 &after = hazeColours[static_cast<size_t>((first + 1) % HAZE_STEPS)];
    return xodk::math::Lerp(before, after, share);
}

// The sky behind a place x, y, z from the eye (y up): skyBehind at its heading and elevation.
Vector3 SkyBehind(float x, float y, float z)
{
    float step = DiamondAngle(x, z) * (HAZE_STEPS / 4.0f);
    auto first = static_cast<int>(step);
    float share = step - static_cast<float>(first);
    float elevation = y / (std::sqrt(x * x + z * z) + 1.0f);
    float depth = std::clamp(elevation / HAZE_LOWEST, 0.0f, 1.0f) * (HAZE_DEPTHS - 1);
    auto upper = std::min(static_cast<int>(depth), HAZE_DEPTHS - 2);
    float lower = depth - static_cast<float>(upper);
    auto at = [&](int row) {
        const std::array<Vector3, HAZE_STEPS> &ring = skyBehind[static_cast<size_t>(row)];
        return xodk::math::Lerp(ring[static_cast<size_t>(first % HAZE_STEPS)], ring[static_cast<size_t>((first + 1) % HAZE_STEPS)], share);
    };
    return xodk::math::Lerp(at(upper), at(upper + 1), lower);
}

// The sky's own colour along direction: the nebula and the horizon's glow, brightest under the planet.
Vector3 GlowingSky(Vector3 direction, Vector3 nebula)
{
    float heading = std::atan2(direction.x, -direction.z);
    float offPlanet = std::remainder(heading - PLANET_HEADING, 2.0f * PI);
    Vector3 glow = HORIZON_GLOW * (0.75f + 0.7f * std::exp(-offPlanet * offPlanet / 0.3f));
    float elevation = std::asin(std::clamp(direction.y, -1.0f, 1.0f));
    return nebula + glow * (1.1f * std::exp(-std::fabs(elevation) / GLOW_FADE));
}

Vector3 SkyOverHaze(Vector3 direction, Vector3 nebula)
{
    float elevation = std::asin(std::clamp(direction.y, -1.0f, 1.0f)) / HAZE_BAND;
    return xodk::math::Lerp(GlowingSky(direction, nebula), HazeAlong(direction.x, direction.z), std::exp(-elevation * elevation));
}

// The look's finish: the glow, and the haze along the horizon, which the farthest land fades into.
Vector3 FinishSky(Vector3 direction, Vector3 nebula)
{
    return SkyOverHaze(direction, nebula);
}

// The band's axis: square to a great circle through the horizon ahead, climbing 25 degrees to the right.
Vector3 BandAxis()
{
    Vector3 ahead = DirectionOver(AHEAD_HEADING, 0.0f);
    Vector3 right{std::cos(AHEAD_HEADING), 0.0f, std::sin(AHEAD_HEADING)};
    Vector3 climbing = right * std::cos(0.44f) + Vector3{0.0f, std::sin(0.44f), 0.0f};
    return xodk::math::Normalize(xodk::math::Cross(ahead, climbing));
}

const scene::NebulaLook SKY = {
    BandAxis(), {0.03f, 0.04f, 0.20f}, {0.02f, 0.10f, 0.24f}, {0.16f, 0.08f, 0.26f}, SKY_SEED, 0.0f, 0.0f, 0.0f, true, FinishSky,
};

// --- The flight

// The camera chases along a path over the land: forward at FLIGHT_SPEED bytes a second (the 1993 part's four ray steps
// of 160 bytes a tick, at 70 percent), its heading weaving in long, gentle S-curves round PATH_MIDDLE, so the land
// rushes underneath and its turns ease in and out (the user's wish: no jerks); diving, it steers down the valleys, and
// climbing, it pulls up over the crests (the user's wish). It rides over the dunes above the highest ground about it,
// smoothed over a second or so, so it climbs over crests and dips into valleys without bobbing over each dune; it looks
// along its path a moment ahead, pitches with its climb, banks into its turns and looks a little down, where the near
// land streams past.
constexpr double FLIGHT_SPEED = 0.7 * 4.0 * 160.0 * demo::VGA_HZ;
constexpr float PATH_MIDDLE = 0.35f;
// The weave: two sines, each its swing (radians) and its period (seconds), and the second's phase.
constexpr float WEAVE_SWING[2] = {0.55f, 0.3f};
constexpr float WEAVE_PERIOD[2] = {11.0f, 6.5f};
constexpr float WEAVE_PHASE = 1.3f;
// The camera swoops (the user's wish), six times over the part: every SWOOP_PERIOD seconds it eases between climbing
// high, SWOOP_HIGH height units above the ground's smoothed crests for a wide view, and diving low, skimming SWOOP_LOW
// above the ground close under it; never less than PATH_LOWEST above the ground about it.
constexpr float SWOOP_HIGH = 105.0f;
constexpr float SWOOP_LOW = 9.0f;
constexpr float SWOOP_PERIOD = 4.6f;
// The swoops' phase: the flight starts at the top of a climb, level, so the camera does not pitch as the land rises into
// view (the user's words: it jerked just before the flight).
constexpr float SWOOP_PHASE = -0.5f * PI;
constexpr float PATH_LOWEST = 8.0f;
// Diving, the path steers into the valleys (the user's wish): it looks VALLEY_LOOK bytes ahead, compares the ground
// VALLEY_SIDE bytes to either side there, and turns towards the lower at VALLEY_STEER radians a second for each height
// unit between them, at most STEER_FASTEST, easing into a turn over STEER_EASE seconds and never more than STEER_MOST
// off the weave; climbing, it returns to the weave at STEER_RETURN of its offset a second.
constexpr double VALLEY_LOOK = 0.7 * FLIGHT_SPEED;
constexpr double VALLEY_SIDE = 0.3 * FLIGHT_SPEED;
constexpr float VALLEY_STEER = 0.018f;
constexpr float STEER_FASTEST = 0.7f;
constexpr float STEER_EASE = 0.35f;
constexpr float STEER_MOST = 0.9f;
constexpr float STEER_RETURN = 0.8f;
// The ground this far to either side of the path counts for its least clearance.
constexpr double CLEAR_SIDE = 0.06 * FLIGHT_SPEED;
// The view: LOOK_AHEAD seconds along the heading, BANK degrees of roll for each radian a second of turn, PITCH_DOWN
// radians down, and PITCH_WITH_CLIMB times the climb's angle (nose up climbing, down diving), at most PITCH_MOST.
constexpr float LOOK_AHEAD = 0.2f;
constexpr float BANK = 13.0f;
constexpr float PITCH_DOWN = 0.03f;
constexpr float PITCH_WITH_CLIMB = 3.0f;
constexpr float PITCH_MOST = 0.22f;
// The path is worked out at the part's start, PATH_RATE points a second from PATH_FROM to PATH_TO seconds into the flight.
constexpr double PATH_RATE = 120.0;
constexpr double PATH_FROM = -2.0;
constexpr double PATH_TO = 32.0;

// Where the camera is on the ground (x across, y along, in bytes, never wrapped: the grid wraps each wave's own axis),
// its height above the waves' zero (in bytes, as the land's vertices are), where it looks (heading, pitch down, roll,
// in radians) and its climb (rise over run).
struct Camera {
    double x;
    double y;
    float height;
    float heading;
    float pitch;
    float roll;
    float climb;
};

// The path's points: place on the ground, height, heading and how fast it turns (radians a second).
struct PathPoint {
    double x;
    double y;
    float height;
    float heading;
    float turn;
};

std::vector<PathPoint> path;

// The weave's heading flight seconds into the flight.
float PathHeading(double flight)
{
    auto time = static_cast<float>(flight);
    return PATH_MIDDLE + WEAVE_SWING[0] * std::sin(2.0f * PI * time / WEAVE_PERIOD[0]) +
           WEAVE_SWING[1] * std::sin(2.0f * PI * time / WEAVE_PERIOD[1] + WEAVE_PHASE);
}


// The field's height at a place on the ground.
float GroundAt(double x, double y)
{
    double second = std::cos(SECOND_AXIS_ANGLE) * y - std::sin(SECOND_AXIS_ANGLE) * x;
    return HeightAt(static_cast<float>(std::fmod(x, static_cast<double>(FIELD_SPAN))), static_cast<float>(std::fmod(second, static_cast<double>(FIELD_SPAN))));
}

// values blurred along their length by a box radius points wide, three times (nearly a Gaussian).
void BlurAlong(std::vector<float> &values, int radius)
{
    std::vector<float> blurred(values.size());
    auto count = static_cast<int>(values.size());
    for (int pass = 0; pass < 3; pass++) {
        for (int point = 0; point < count; point++) {
            float sum = 0.0f;
            for (int near = -radius; near <= radius; near++)
                sum += values[static_cast<size_t>(std::clamp(point + near, 0, count - 1))];
            blurred[static_cast<size_t>(point)] = sum / static_cast<float>(2 * radius + 1);
        }
        values.swap(blurred);
    }
}

// The highest of values within reach points before and after each point.
std::vector<float> HighestAbout(const std::vector<float> &values, int before, int after)
{
    auto count = static_cast<int>(values.size());
    std::vector<float> highest(values.size());
    for (int point = 0; point < count; point++) {
        float most = values[static_cast<size_t>(point)];
        for (int near = std::max(0, point - before); near <= std::min(count - 1, point + after); near++)
            most = std::max(most, values[static_cast<size_t>(near)]);
        highest[static_cast<size_t>(point)] = most;
    }
    return highest;
}

// How low the swoop is flight seconds into the flight: 1 diving low, 0 climbing high, easing between.
float DiveAt(double flight)
{
    float dive = 0.5f + 0.5f * std::sin(2.0f * PI * static_cast<float>(flight) / SWOOP_PERIOD + SWOOP_PHASE);
    return dive * dive * (3.0f - 2.0f * dive);
}

// Works out the path: the places by adding up the heading's steps from the flight's start both ways (before it, the
// weave; after it, the weave steered into the valleys while diving, see VALLEY_STEER), the ground under them, and the
// height riding over it.
void MakePath()
{
    auto count = static_cast<size_t>((PATH_TO - PATH_FROM) * PATH_RATE) + 1;
    auto start = static_cast<size_t>(-PATH_FROM * PATH_RATE);
    path.assign(count, PathPoint{0.0, 0.0, 0.0f, 0.0f, 0.0f});
    constexpr double step = 1.0 / PATH_RATE;
    for (size_t point = 0; point <= start; point++)
        path[point].heading = PathHeading(PATH_FROM + static_cast<double>(point) * step);
    float steer = 0.0f;      // radians off the weave
    float steering = 0.0f;   // and how fast that changes, radians a second
    for (size_t point = start + 1; point < count; point++) {
        double middle = PATH_FROM + (static_cast<double>(point) - 0.5) * step;
        float heading = PathHeading(middle) + steer;
        path[point].x = path[point - 1].x + FLIGHT_SPEED * step * std::sin(heading);
        path[point].y = path[point - 1].y + FLIGHT_SPEED * step * std::cos(heading);
        path[point].heading = heading;
        // Diving, it turns towards the lower side of the ground ahead, so it runs down the valleys between the dunes;
        // climbing, it eases back onto the weave and flies straight over the crests.
        double aheadX = path[point].x + VALLEY_LOOK * std::sin(heading);
        double aheadY = path[point].y + VALLEY_LOOK * std::cos(heading);
        double sideX = VALLEY_SIDE * std::cos(heading);
        double sideY = -VALLEY_SIDE * std::sin(heading);
        float lowerRight = GroundAt(aheadX - sideX, aheadY - sideY) - GroundAt(aheadX + sideX, aheadY + sideY);
        float dive = DiveAt(middle);
        float wanted = std::clamp(VALLEY_STEER * lowerRight * dive - STEER_RETURN * steer * (1.0f - dive), -STEER_FASTEST, STEER_FASTEST);
        steering += (wanted - steering) * static_cast<float>(step) / STEER_EASE;
        steer = std::clamp(steer + steering * static_cast<float>(step), -STEER_MOST, STEER_MOST);
    }
    for (size_t point = start; point > 0; point--) {
        double middle = PATH_FROM + (static_cast<double>(point) - 0.5) * step;
        float heading = PathHeading(middle);
        path[point - 1].x = path[point].x - FLIGHT_SPEED * step * std::sin(heading);
        path[point - 1].y = path[point].y - FLIGHT_SPEED * step * std::cos(heading);
    }
    // The turn, from the headings, smoothed, for the bank.
    std::vector<float> turns(count, 0.0f);
    for (size_t point = 1; point + 1 < count; point++)
        turns[point] = (path[point + 1].heading - path[point - 1].heading) / static_cast<float>(2.0 * step);
    BlurAlong(turns, static_cast<int>(PATH_RATE) / 8);
    for (size_t point = 0; point < count; point++)
        path[point].turn = turns[point];
    std::vector<float> ground(count);
    for (size_t point = 0; point < count; point++)
        ground[point] = GroundAt(path[point].x, path[point].y);
    // The crests from half a second behind to a second ahead, smoothed over about a second, which the high swoops ride
    // over; the ground just about the camera, smoothed a little, which the low ones skim; and the ground close by, which
    // the camera always stays PATH_LOWEST above.
    auto rate = static_cast<int>(PATH_RATE);
    std::vector<float> crests = HighestAbout(ground, rate / 2, rate);
    BlurAlong(crests, rate / 4);
    std::vector<float> skim = HighestAbout(ground, rate / 6, rate / 3);
    BlurAlong(skim, rate / 6);
    // Close by takes in the ground to either side too, as the path now runs between the dunes.
    std::vector<float> beside(count);
    for (size_t point = 0; point < count; point++) {
        double sideX = CLEAR_SIDE * std::cos(path[point].heading);
        double sideY = -CLEAR_SIDE * std::sin(path[point].heading);
        beside[point] = std::max({ground[point], GroundAt(path[point].x - sideX, path[point].y - sideY),
                                  GroundAt(path[point].x + sideX, path[point].y + sideY)});
    }
    std::vector<float> close = HighestAbout(beside, rate / 8, rate / 4);
    std::vector<float> height(count);
    for (size_t point = 0; point < count; point++) {
        float dive = DiveAt(PATH_FROM + static_cast<double>(point) / PATH_RATE);
        float swoop = crests[point] + SWOOP_HIGH + (skim[point] + SWOOP_LOW - crests[point] - SWOOP_HIGH) * dive;
        height[point] = std::max(swoop, close[point] + PATH_LOWEST);
    }
    BlurAlong(height, rate / 8);
    for (size_t point = 0; point < count; point++)
        path[point].height = height[point] * HEIGHT_SCALE;
}

// The path's place and height flight seconds into the flight, between its two nearest points.
PathPoint PathAt(double flight)
{
    double place = (std::clamp(flight, PATH_FROM, PATH_TO) - PATH_FROM) * PATH_RATE;
    auto point = std::min(static_cast<size_t>(place), path.size() - 2);
    double share = place - static_cast<double>(point);
    const PathPoint &before = path[point];
    const PathPoint &after = path[point + 1];
    auto part = static_cast<float>(share);
    return PathPoint{before.x + (after.x - before.x) * share, before.y + (after.y - before.y) * share, before.height + (after.height - before.height) * part,
                     before.heading + (after.heading - before.heading) * part, before.turn + (after.turn - before.turn) * part};
}

// The camera flight seconds into the flight.
Camera CameraAt(double flight)
{
    PathPoint here = PathAt(flight);
    constexpr double reach = 0.1;
    float rise = PathAt(flight + reach).height - PathAt(flight - reach).height;
    float climb = rise / static_cast<float>(2.0 * reach * FLIGHT_SPEED);
    float pitch = PITCH_DOWN - std::clamp(PITCH_WITH_CLIMB * std::atan(climb), -PITCH_MOST, PITCH_MOST);
    PathPoint ahead = PathAt(flight + LOOK_AHEAD);
    float roll = BANK * PI / 180.0f * ahead.turn;
    return Camera{here.x, here.y, here.height, ahead.heading, pitch, roll, climb};
}

// --- The landscape

// The 1993 view's framing: the horizon 79 of 200 rows from the top, the screen as wide as half the depth.
constexpr float HORIZON_ROW = 79.0f;
constexpr float VIEW_ROWS = 200.0f;
constexpr float ROW_SLOPE = 1.2f / 320.0f;
// The grid is anchored to the ground, so each vertex stays on its point of the field while the camera flies and turns:
// GRID_LEVELS square grids of GRID_CELLS x GRID_CELLS cells around the camera, the finest FINEST_SPACING bytes apart and
// each next twice as coarse with a hole where the finer one lies, each snapped to whole cells of the next as the camera
// moves; the coarsest reaches FARTHEST, twice as far as the 1993 rays went, so the land runs on into the haze nearly to
// the horizon. Every cell in view is 30 to 60 pixels across: the dunes' outlines stay round, and the 1.6 builds and draws
// the grid in a few milliseconds (cells half as wide, four times as many vertices, cost it some 35 ms a frame,
// 2026-12-06).
constexpr int GRID_LEVELS = 5;
constexpr int GRID_CELLS = 64;
constexpr int FINEST_SPACING = 128;
constexpr float FARTHEST = 62000.0f;
// Cells wider than the screen's sides by this slope (the screen's is 0.67, more as the camera banks) are drawn; the
// rest are out of view.
constexpr float VIEW_SIDE_SLOPE = 1.0f;

// The ripples drift across the ground this many bytes a second, along x and y.
constexpr float RIPPLE_DRIFT_X = 260.0f;
constexpr float RIPPLE_DRIFT_Y = 170.0f;

// Where a finer level lies in a coarser one, in the coarser one's cells: first column, first row, count (0 for none).
struct Hole {
    int column;
    int row;
    int count;
};

// Each grid point's vertex in this frame's list, or -1 while it is not needed.
std::array<int, (GRID_CELLS + 1) * (GRID_CELLS + 1)> levelVertices{};

// A vertex of the landscape: relative to the camera on the ground, x across, y up and z towards the viewer at heading 0;
// its places along the two waves (in turns) and on the ripples' and the fine relief's tiles, its colour in the palette and the haze's colour
// along it. paletteIndex is where its colour comes from.
struct LandVertex {
    float position[3];
    float firstWave;
    float secondWave;
    float ripples[2];
    float detail[2];
    GLubyte colour[4];
    float haze[3];
    float paletteIndex;
};

std::vector<LandVertex> landVertices;  // this frame's grid
// The grid goes to the GPU in a buffer object, each frame's in the other (the GPU may still be drawing the last), one copy
// of the whole: drawn from client memory, the GL's copy of each attribute of each vertex cost a 1.6 some 20 ms a frame
// (2026-12-06).
std::array<GLuint, 2> landBuffers = {0, 0};
std::array<size_t, 2> landBufferBytes = {0, 0};
size_t landBufferDrawn = 0;  // the buffer holding this frame's grid
std::vector<GLushort> landTriangles;   // this frame's cells in view
bool wavesLoaded = false;

// The 1993 palette (COMAN's main): colour index i comes from step a = (223 - i) x 26 / 22 of a ramp from bright blue
// through blue and purple to black, with a touch of red near its dark end, everything half again as bright. Here it is
// the land's colour under the light, darker (LAND_SHADE) and turned towards violet (LAND_VIOLET), so the land and the
// blue sky read apart.
constexpr int PALETTE_ENTRIES = 256;
constexpr float LAND_SHADE = 0.58f;
constexpr float LAND_VIOLET = 0.85f;
std::array<std::array<GLubyte, 3>, PALETTE_ENTRIES> palette{};

void MakePalette()
{
    for (int index = 0; index < PALETTE_ENTRIES; index++) {
        float step = (223.0f - static_cast<float>(index)) * 26.0f / 22.0f;
        float green = 0.0f;
        float blue = 0.0f;
        float red = 0.0f;
        if (step >= 0.0f && step < 256.0f) {
            green = std::clamp((230.0f - step) / 4.0f + 8.0f * std::sin(2.0f * PI * step / 256.0f), 0.0f, 63.0f);
            blue = std::min((255.0f - step) / 3.0f, 63.0f);
            red = (40.0f - std::min(std::fabs(step - 220.0f), 40.0f)) / 3.0f;
        }
        // Turned towards violet (the user's wish: the land purple, the sky blue): red from the blue, less green.
        red += LAND_VIOLET * blue;
        green *= 1.0f - 0.6f * LAND_VIOLET;
        std::array<GLubyte, 3> &entry = palette[static_cast<size_t>(index)];
        entry[0] = static_cast<GLubyte>(255.0f * LAND_SHADE * std::min(red * 1.5f, 63.0f) / 63.0f);
        entry[1] = static_cast<GLubyte>(255.0f * LAND_SHADE * std::min(green * 1.5f, 63.0f) / 63.0f);
        entry[2] = static_cast<GLubyte>(255.0f * LAND_SHADE * std::min(blue * 1.5f, 63.0f) / 63.0f);
    }
}

// What a vertex shows beyond its place: its colour in the palette and the haze along it.
void FinishVertex(LandVertex &vertex)
{
    auto index = static_cast<size_t>(std::clamp(vertex.paletteIndex, 0.0f, static_cast<float>(PALETTE_ENTRIES - 1)));
    vertex.colour[0] = palette[index][0];
    vertex.colour[1] = palette[index][1];
    vertex.colour[2] = palette[index][2];
    vertex.colour[3] = 255;
    Vector3 haze = SkyBehind(vertex.position[0], vertex.position[1], vertex.position[2]);
    vertex.haze[0] = haze.x;
    vertex.haze[1] = haze.y;
    vertex.haze[2] = haze.z;
}

// The first cell of a level spacing bytes apart, snapped to whole cells of the next level.
int64_t LevelOrigin(double place, int spacing)
{
    return static_cast<int64_t>(std::floor(place / (2.0 * spacing))) * 2 - GRID_CELLS / 2;
}

// One level of the grid, spacing bytes apart, seconds into the part: the corners of its cells in view outside hole, as
// they are needed, and the cells.
void BuildLevel(const Camera &camera, int spacing, const Hole &hole, bool outermost, double seconds)
{
    constexpr int width = GRID_CELLS + 1;
    levelVertices.fill(-1);
    int64_t originColumn = LevelOrigin(camera.x, spacing);
    int64_t originRow = LevelOrigin(camera.y, spacing);
    float axisSine = std::sin(SECOND_AXIS_ANGLE);
    float axisCosine = std::cos(SECOND_AXIS_ANGLE);
    // Each wave's axis and the ripples' tiles wrap at whole turns counted from the camera's, the same for every vertex of
    // the frame, so the texture coordinates run on smoothly across a turn. Everything is measured from the level's
    // first point, in doubles once, then in floats.
    double cornerX = static_cast<double>(originColumn) * spacing;
    double cornerY = static_cast<double>(originRow) * spacing;
    double cameraSecond = axisCosine * camera.y - axisSine * camera.x;
    auto cornerAside = static_cast<float>(cornerX - camera.x);
    auto cornerAhead = static_cast<float>(cornerY - camera.y);
    auto cornerFirst = static_cast<float>(cornerX - FIELD_SPAN * std::floor(camera.x / FIELD_SPAN));
    auto cornerSecond = static_cast<float>(axisCosine * cornerY - axisSine * cornerX - FIELD_SPAN * std::floor(cameraSecond / FIELD_SPAN));
    auto drift = static_cast<float>(std::fmod(seconds, 600.0));
    auto cornerRippleX = static_cast<float>(cornerX - RIPPLE_TILE * std::floor(camera.x / RIPPLE_TILE)) + RIPPLE_DRIFT_X * drift;
    auto cornerRippleY = static_cast<float>(cornerY - RIPPLE_TILE * std::floor(camera.y / RIPPLE_TILE)) + RIPPLE_DRIFT_Y * drift;
    auto cornerDetailX = static_cast<float>(cornerX - DETAIL_TILE * std::floor(camera.x / DETAIL_TILE));
    auto cornerDetailY = static_cast<float>(cornerY - DETAIL_TILE * std::floor(camera.y / DETAIL_TILE));
    auto step = static_cast<float>(spacing);
    // The grid point's vertex, made the first time a cell in view needs it.
    auto need = [&](int point) {
        if (levelVertices[static_cast<size_t>(point)] >= 0)
            return levelVertices[static_cast<size_t>(point)];
        auto column = static_cast<float>(point % width);
        auto row = static_cast<float>(point / width);
        float aside = cornerAside + column * step;
        float ahead = cornerAhead + row * step;
        float alongFirst = cornerFirst + column * step;
        float alongSecond = cornerSecond + (axisCosine * row - axisSine * column) * step;
        WavePlace onFirst = PlaceOnWave(alongFirst);
        WavePlace onSecond = PlaceOnWave(alongSecond);
        float field = ReadWave(firstWave, onFirst) + ReadWave(secondWave, onSecond);
        LandVertex vertex{};
        vertex.position[0] = aside;
        vertex.position[1] = field * HEIGHT_SCALE - camera.height;
        vertex.position[2] = -ahead;
        vertex.firstWave = alongFirst / FIELD_SPAN;
        vertex.secondWave = alongSecond / FIELD_SPAN;
        vertex.ripples[0] = (cornerRippleX + column * step) / RIPPLE_TILE;
        vertex.ripples[1] = (cornerRippleY + row * step) / RIPPLE_TILE;
        vertex.detail[0] = (cornerDetailX + column * step) / DETAIL_TILE;
        vertex.detail[1] = (cornerDetailY + row * step) / DETAIL_TILE;
        // The 1993 colour: (height + 140 + 256) / 2 of the palette.
        vertex.paletteIndex = (field + 156.0f) * 0.5f;
        FinishVertex(vertex);
        auto index = static_cast<int>(landVertices.size());
        landVertices.push_back(vertex);
        levelVertices[static_cast<size_t>(point)] = index;
        return index;
    };
    float sine = std::sin(camera.heading);
    float cosine = std::cos(camera.heading);
    // Only the cells round the wedge in view are looked at: its corners' columns and rows.
    float lowAside = 0.0f;
    float highAside = 0.0f;
    float lowAhead = 0.0f;
    float highAhead = 0.0f;
    bool firstCorner = true;
    for (float forward : {0.0f, FARTHEST}) {
        for (float side : {-1.0f, 1.0f}) {
            float across = side * VIEW_SIDE_SLOPE * forward;
            float aside = forward * sine + across * cosine;
            float ahead = forward * cosine - across * sine;
            lowAside = firstCorner ? aside : std::min(lowAside, aside);
            highAside = firstCorner ? aside : std::max(highAside, aside);
            lowAhead = firstCorner ? ahead : std::min(lowAhead, ahead);
            highAhead = firstCorner ? ahead : std::max(highAhead, ahead);
            firstCorner = false;
        }
    }
    auto cellOf = [step](float place, float corner) {
        return std::clamp(static_cast<int>((place - corner) / step + 4096.0f) - 4096, 0, GRID_CELLS);
    };
    int firstColumn = cellOf(lowAside - 2.0f * step, cornerAside);
    int lastColumn = cellOf(highAside + 2.0f * step, cornerAside);
    int firstRow = cellOf(lowAhead - 2.0f * step, cornerAhead);
    int lastRow = cellOf(highAhead + 2.0f * step, cornerAhead);
    for (int row = firstRow; row < lastRow; row++) {
        // The columns of the row that can be in view: each test below is linear in aside, so it keeps aside above or
        // below a bound; only the columns within all four (and one more each side) are looked at.
        float ahead = cornerAhead + (static_cast<float>(row) + 0.5f) * step;
        float lowest = -1e30f;
        float highest = 1e30f;
        auto keep = [&lowest, &highest](float slope, float offset) {
            // slope x aside + offset >= 0
            if (slope > 1e-6f)
                lowest = std::max(lowest, -offset / slope);
            else if (slope < -1e-6f)
                highest = std::min(highest, -offset / slope);
            else if (offset < 0.0f)
                highest = lowest - 1.0f;
        };
        keep(sine, ahead * cosine + 1.5f * step);
        keep(-sine, FARTHEST + step - ahead * cosine);
        keep(VIEW_SIDE_SLOPE * sine - cosine, VIEW_SIDE_SLOPE * ahead * cosine + 1.5f * step + ahead * sine);
        keep(VIEW_SIDE_SLOPE * sine + cosine, VIEW_SIDE_SLOPE * ahead * cosine + 1.5f * step - ahead * sine);
        if (highest < lowest)
            continue;
        // Within the level, so the bounds stay finite.
        lowest = std::max(lowest, cornerAside - step);
        highest = std::min(highest, cornerAside + (GRID_CELLS + 1) * step);
        int rowFirst = std::max(firstColumn, cellOf(lowest, cornerAside) - 1);
        int rowLast = std::min(lastColumn, cellOf(highest, cornerAside) + 1);
        for (int column = rowFirst; column < rowLast; column++) {
            bool inHole = column >= hole.column && column < hole.column + hole.count && row >= hole.row && row < hole.row + hole.count;
            if (inHole)
                continue;
            float aside = cornerAside + (static_cast<float>(column) + 0.5f) * step;
            float forward = aside * sine + ahead * cosine;
            float across = aside * cosine - ahead * sine;
            if (forward < -1.5f * step || forward > FARTHEST + step || std::fabs(across) > VIEW_SIDE_SLOPE * forward + 1.5f * step)
                continue;
            int point = row * width + column;
            auto topLeft = static_cast<GLushort>(need(point));
            auto topRight = static_cast<GLushort>(need(point + 1));
            auto bottomLeft = static_cast<GLushort>(need(point + width));
            auto bottomRight = static_cast<GLushort>(need(point + width + 1));
            const GLushort cell[6] = {topLeft, bottomLeft, topRight, topRight, bottomLeft, bottomRight};
            landTriangles.insert(landTriangles.end(), cell, cell + 6);
        }
    }
    if (outermost)
        return;
    // The outer points between two of the next level's take their neighbours' average, so the levels meet without cracks.
    auto average = [&](int middle, int before, int after) {
        int vertex = levelVertices[static_cast<size_t>(middle)];
        if (vertex < 0)
            return;
        // Both indices first: making a vertex can move the list, which would leave a reference into it dangling.
        int beforeIndex = need(before);
        int afterIndex = need(after);
        const LandVertex &first = landVertices[static_cast<size_t>(beforeIndex)];
        const LandVertex &second = landVertices[static_cast<size_t>(afterIndex)];
        float height = 0.5f * (first.position[1] + second.position[1]);
        float paletteIndex = 0.5f * (first.paletteIndex + second.paletteIndex);
        LandVertex &averaged = landVertices[static_cast<size_t>(vertex)];
        averaged.position[1] = height;
        averaged.paletteIndex = paletteIndex;
        FinishVertex(averaged);
    };
    for (int point = 1; point < GRID_CELLS; point += 2) {
        average(point, point - 1, point + 1);
        average(GRID_CELLS * width + point, GRID_CELLS * width + point - 1, GRID_CELLS * width + point + 1);
        average(point * width, (point - 1) * width, (point + 1) * width);
        average(point * width + GRID_CELLS, (point - 1) * width + GRID_CELLS, (point + 1) * width + GRID_CELLS);
    }
}

// The whole grid around the camera, seconds into the part.
void BuildLand(const Camera &camera, double seconds)
{
    landVertices.clear();
    landTriangles.clear();
    for (int level = 0; level < GRID_LEVELS; level++) {
        int spacing = FINEST_SPACING << level;
        Hole hole{0, 0, 0};
        if (level > 0) {
            int finer = spacing / 2;
            hole.column = static_cast<int>((LevelOrigin(camera.x, finer) * finer - LevelOrigin(camera.x, spacing) * spacing) / spacing);
            hole.row = static_cast<int>((LevelOrigin(camera.y, finer) * finer - LevelOrigin(camera.y, spacing) * spacing) / spacing);
            hole.count = GRID_CELLS / 2;
        }
        BuildLevel(camera, spacing, hole, level + 1 == GRID_LEVELS, seconds);
    }
}

// --- The surface's textures

// The normal, halved to stay within the combiners' -1 to 1, is the sum of three textures, each holding a vector as
// 0.5 + 0.5 x its value: along the first wave's axis (-slope x height scale / 2, 0, 0); along the second's (its slope's
// parts across and along the ground, and the upright 1/2); and the ripples' tilt times RIPPLE_STRENGTH. The two waves'
// alphas add up to the field's height, 0 in the deepest valley to 1 on the highest crest.
constexpr int SLOPE_TEXELS = 4096;
constexpr int RIPPLE_TEXELS = 512;
constexpr float RIPPLE_STRENGTH = 0.16f;
// The fine relief: DETAIL_TEXELS across its tile, its tilt times DETAIL_STRENGTH.
constexpr int DETAIL_TEXELS = 256;
constexpr float DETAIL_STRENGTH = 0.36f;

GLubyte Encode(float value)
{
    return static_cast<GLubyte>(std::clamp(127.5f + 127.5f * value, 0.0f, 255.0f));
}

GLuint MakeTexture(const GLubyte *pixels, int width, int height)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    return texture;
}

// A wave's slope over a turn of its axis, as the vector across, up and along the ground it adds per unit of slope, and
// its height from lowest (from lowest to highest of the field, spread over the field's range) in alpha.
std::vector<GLubyte> MakeSlopeTexels(const std::vector<float> &wave, const std::vector<float> &slope, Vector3 perSlope, float upright, float lowest,
                                     float range)
{
    std::vector<GLubyte> pixels(SLOPE_TEXELS * 4);
    for (int texel = 0; texel < SLOPE_TEXELS; texel++) {
        float offset = (static_cast<float>(texel) + 0.5f) * FIELD_SPAN / SLOPE_TEXELS;
        float value = 0.5f * HEIGHT_SCALE * ReadWave(slope, offset);
        GLubyte *pixel = &pixels[static_cast<size_t>(texel * 4)];
        pixel[0] = Encode(value * perSlope.x);
        pixel[1] = Encode(upright);
        pixel[2] = Encode(value * perSlope.z);
        pixel[3] = static_cast<GLubyte>(255.0f * std::clamp((ReadWave(wave, offset) - lowest) / range, 0.0f, 1.0f));
    }
    return pixels;
}

// Ripples like wind on dunes: long ripples with gentle backs and steep fronts, their crests wandering, crossed by a
// fainter set and fine grain, each a whole number of times across the tile. The texture holds their tilt across and along
// the ground, and in alpha thin glowing lines along the crests. Worked out on the thread that prepares the part.
void MakeRippleTexels(std::vector<GLubyte> &pixels)
{
    constexpr int size = RIPPLE_TEXELS;
    std::vector<float> heights(static_cast<size_t>(size * size));
    std::vector<float> crests(static_cast<size_t>(size * size));
    for (int down = 0; down < size; down++) {
        for (int across = 0; across < size; across++) {
            float u = static_cast<float>(across) / size;
            float v = static_cast<float>(down) / size;
            float wander = 2.0f * PI * (render::TiledNoise(across, down, size, SKY_SEED + 5) - 0.5f);
            float grain = render::TiledNoise((across * 4) & (size - 1), (down * 4) & (size - 1), size, SKY_SEED + 7);
            float main = 2.0f * PI * (13.0f * u + 5.0f * v) + 2.4f * wander;
            float cross = 2.0f * PI * (-4.0f * u + 19.0f * v) + 1.8f * wander;
            float height = std::sin(main) + 0.3f * std::sin(2.0f * main) + 0.15f * std::sin(cross) + 0.6f * grain;
            heights[static_cast<size_t>(down * size + across)] = height;
            // The crests: where main is a quarter turn past its zero, narrowed sharply, and fainter along the cross set.
            float mainCrest = std::max(0.0f, std::cos(main - 1.1f));
            float crossCrest = std::max(0.0f, std::cos(cross - 1.57f));
            float main2 = mainCrest * mainCrest;
            float main16 = main2 * main2 * main2 * main2;
            main16 *= main16;
            mainCrest = main16 * main2;
            float cross8 = crossCrest * crossCrest * crossCrest * crossCrest;
            cross8 *= cross8;
            crossCrest = cross8 * cross8 * cross8;
            crests[static_cast<size_t>(down * size + across)] = std::clamp(mainCrest + 0.2f * crossCrest, 0.0f, 1.0f);
        }
    }
    pixels.assign(static_cast<size_t>(size * size * 4), 0);
    for (int down = 0; down < size; down++) {
        for (int across = 0; across < size; across++) {
            auto at = [&](int x, int y) {
                return heights[static_cast<size_t>((y & (size - 1)) * size + (x & (size - 1)))];
            };
            // A height unit's change over a texel tilts the surface by about 0.04: within -1 to 1 after the scaling.
            float tiltAcross = -(at(across + 1, down) - at(across - 1, down)) * 0.5f * 4.0f;
            float tiltAlong = (at(across, down + 1) - at(across, down - 1)) * 0.5f * 4.0f;
            GLubyte *pixel = &pixels[static_cast<size_t>((down * size + across) * 4)];
            pixel[0] = Encode(tiltAcross);
            pixel[1] = Encode(0.0f);
            pixel[2] = Encode(tiltAlong);
            pixel[3] = static_cast<GLubyte>(255.0f * crests[static_cast<size_t>(down * size + across)]);
        }
    }
}

// The planet's face, PLANET_TEXELS across (RGBA, alpha its cover), worked out on the thread that prepares the part.
void MakePlanetTexels(std::vector<GLubyte> &pixels)
{
    constexpr int size = PLANET_TEXELS;
    pixels.assign(static_cast<size_t>(size * size * 4), 0);
    for (int down = 0; down < size; down++) {
        for (int across = 0; across < size; across++) {
            float x = 2.0f * (static_cast<float>(across) + 0.5f) / size - 1.0f;
            float y = 1.0f - 2.0f * (static_cast<float>(down) + 0.5f) / size;
            float cover = 0.0f;
            Vector3 colour = PlanetColour(x, y, static_cast<float>(size), cover);
            GLubyte *pixel = &pixels[static_cast<size_t>((down * size + across) * 4)];
            pixel[0] = static_cast<GLubyte>(255.0f * std::clamp(colour.x, 0.0f, 1.0f));
            pixel[1] = static_cast<GLubyte>(255.0f * std::clamp(colour.y, 0.0f, 1.0f));
            pixel[2] = static_cast<GLubyte>(255.0f * std::clamp(colour.z, 0.0f, 1.0f));
            pixel[3] = static_cast<GLubyte>(255.0f * cover);
        }
    }
}

// The haze round the horizon: the sky just above it, blurred along the horizon.
void MakeHaze(std::array<Vector3, HAZE_STEPS> &haze)
{
    std::array<Vector3, HAZE_STEPS> sharp{};
    for (int step = 0; step < HAZE_STEPS; step++) {
        float heading = HeadingOfDiamond(4.0f * static_cast<float>(step) / HAZE_STEPS);
        Vector3 sum{0.0f, 0.0f, 0.0f};
        for (float elevation : {0.01f, 0.03f, 0.05f}) {
            Vector3 direction = DirectionOver(heading, elevation);
            sum += GlowingSky(direction, scene::NebulaColour(SKY, direction));
        }
        sharp[static_cast<size_t>(step)] = sum / 3.0f;
    }
    for (int step = 0; step < HAZE_STEPS; step++) {
        Vector3 sum{0.0f, 0.0f, 0.0f};
        for (int near = -2; near <= 2; near++)
            sum += sharp[static_cast<size_t>((step + near + HAZE_STEPS) % HAZE_STEPS)];
        haze[static_cast<size_t>(step)] = sum / 5.0f;
    }
    // The sky behind the land at each depth below the horizon, blurred over a few nearby directions.
    for (int depth = 0; depth < HAZE_DEPTHS; depth++) {
        float elevation = HAZE_LOWEST * static_cast<float>(depth) / (HAZE_DEPTHS - 1);
        for (int step = 0; step < HAZE_STEPS; step++) {
            Vector3 sum{0.0f, 0.0f, 0.0f};
            for (float aside : {-0.6f, 0.0f, 0.6f}) {
                for (float lift : {-0.015f, 0.015f}) {
                    float heading = HeadingOfDiamond(4.0f * (static_cast<float>(step) + aside) / HAZE_STEPS);
                    Vector3 direction = DirectionOver(heading, elevation + lift);
                    sum += FinishSky(direction, scene::NebulaColour(SKY, direction));
                }
            }
            skyBehind[static_cast<size_t>(depth)][static_cast<size_t>(step)] = sum / 6.0f;
        }
    }
}

// The fine relief, like weathered rock and grit (the user's wish for bump mapping): ridged noise for cracks and ledges
// with a finer grain over it, as tilts across and along the ground. Worked out on the thread that prepares the part.
void MakeDetailTexels(std::vector<GLubyte> &pixels)
{
    constexpr int size = DETAIL_TEXELS;
    std::vector<float> heights(static_cast<size_t>(size * size));
    for (int down = 0; down < size; down++) {
        for (int across = 0; across < size; across++) {
            float ridged = 1.0f - std::fabs(2.0f * render::TiledNoise(across, down, size, SKY_SEED + 21) - 1.0f);
            float grain = render::TiledNoise((across * 4) & (size - 1), (down * 4) & (size - 1), size, SKY_SEED + 23);
            heights[static_cast<size_t>(down * size + across)] = ridged * ridged + 0.35f * grain;
        }
    }
    pixels.assign(static_cast<size_t>(size * size * 4), 0);
    for (int down = 0; down < size; down++) {
        for (int across = 0; across < size; across++) {
            auto at = [&](int x, int y) {
                return heights[static_cast<size_t>((y & (size - 1)) * size + (x & (size - 1)))];
            };
            float tiltAcross = -(at(across + 1, down) - at(across - 1, down)) * 6.0f;
            float tiltAlong = (at(across, down + 1) - at(across, down - 1)) * 6.0f;
            GLubyte *pixel = &pixels[static_cast<size_t>((down * size + across) * 4)];
            pixel[0] = Encode(tiltAcross);
            pixel[1] = Encode(0.0f);
            pixel[2] = Encode(tiltAlong);
            pixel[3] = 255;
        }
    }
}

// The mist's texture, MIST_TEXELS across.
constexpr int MIST_TEXELS = 128;

// The mist's texture (luminance and alpha): cloudy wisps in a soft oval, densest in its middle.
void MakeMistTexels(std::vector<GLubyte> &texels)
{
    constexpr int size = MIST_TEXELS;
    texels.assign(static_cast<size_t>(size * size * 2), 0);
    for (int down = 0; down < size; down++) {
        for (int across = 0; across < size; across++) {
            float x = 2.0f * (static_cast<float>(across) + 0.5f) / size - 1.0f;
            float y = 2.0f * (static_cast<float>(down) + 0.5f) / size - 1.0f;
            float oval = std::clamp(1.0f - (x * x + y * y), 0.0f, 1.0f);
            float clouds = render::TiledNoise(across, down, size, SKY_SEED + 11);
            float wisps = std::clamp((clouds - 0.3f) / 0.45f, 0.0f, 1.0f);
            GLubyte *texel = &texels[static_cast<size_t>((down * size + across) * 2)];
            texel[0] = 255;
            texel[1] = static_cast<GLubyte>(255.0f * oval * oval * (0.35f + 0.65f * wisps * wisps));
        }
    }
}

// --- Preparing

// The waves, the flight's path, the nebula, the planet, the ripples and the haze take a couple of seconds to work out:
// the preparation's worker does it ahead (demo/preparation.hpp), and its textures are made between frames.
bool prepared = false;
std::vector<GLubyte> firstSlopeTexels;
std::vector<GLubyte> secondSlopeTexels;
demo::preparation::Ticket preparedTicket = 0;
std::vector<render::CompressedTexels> nebulaBlocks;
render::CompressedTexels planetBlocks;
std::vector<GLubyte> rippleTexels;
std::vector<GLubyte> mistTexels;
std::vector<GLubyte> detailTexels;

void Prepare()
{
    wavesLoaded = LoadWave("COMAN_W1.BIN", firstWave, firstSlope) && LoadWave("COMAN_W2.BIN", secondWave, secondSlope);
    MakePalette();
    // The two waves' heights share the slope textures' alpha: each from its lowest, over the sum of their ranges.
    float firstLowest = 0.0f;
    float secondLowest = 0.0f;
    float fieldRange = 1.0f;
    if (wavesLoaded) {
        auto [firstLow, firstHigh] = std::minmax_element(firstWave.begin(), firstWave.end());
        auto [secondLow, secondHigh] = std::minmax_element(secondWave.begin(), secondWave.end());
        firstLowest = *firstLow;
        secondLowest = *secondLow;
        fieldRange = (*firstHigh - *firstLow) + (*secondHigh - *secondLow);
    }
    float axisSine = std::sin(SECOND_AXIS_ANGLE);
    float axisCosine = std::cos(SECOND_AXIS_ANGLE);
    // The normal is (-slope across x scale, 1, slope along x scale): the first wave's slope adds across only, the second's
    // turns with its axis (its slope across is -sin, along cos of its own).
    firstSlopeTexels = MakeSlopeTexels(firstWave, firstSlope, Vector3{-1.0f, 0.0f, 0.0f}, 0.0f, firstLowest, fieldRange);
    secondSlopeTexels = MakeSlopeTexels(secondWave, secondSlope, Vector3{axisSine, 0.0f, axisCosine}, 0.5f, secondLowest, fieldRange);
    if (wavesLoaded)
        MakePath();
    MakeHaze(hazeColours);
    std::vector<uint8_t> nebulaTexels;
    scene::MakeNebulaTexels(SKY, nebulaTexels);
    nebulaBlocks = scene::CompressNebulaTexels(nebulaTexels);
    nebulaTexels = std::vector<uint8_t>();
    std::vector<GLubyte> planetTexels;
    MakePlanetTexels(planetTexels);
    planetBlocks = render::CompressMipmapped(std::move(planetTexels), PLANET_TEXELS, PLANET_TEXELS, true);
    MakeRippleTexels(rippleTexels);
    MakeMistTexels(mistTexels);
    MakeDetailTexels(detailTexels);
}

// --- Drawing

// The light. The moon high overhead (above the top of the screen, so the land is lit evenly rather than flashing as its
// crests catch a low light, the user's wish) over the middle of the camera's weave, a little violet from the nebula, and
// the nebula's violet light every surface gets. The land is matte (the user's wish): no sheen, nothing mirrored. The
// crests glow in CREST_GLOW, along the ripples' crests and softly all over.
constexpr float MOON_HEADING = 0.53f;
constexpr float MOON_ELEVATION = 0.95f;
constexpr GLfloat MOON_LIGHT[4] = {0.80f, 0.76f, 0.92f, 0.0f};
constexpr GLfloat SKY_LIGHT[4] = {0.26f, 0.22f, 0.40f, 0.0f};
constexpr GLfloat CREST_GLOW[4] = {0.03f, 0.50f, 0.75f, 0.0f};
constexpr float SOFT_CREST_GLOW = 0.3f;
// The land fades into the sky behind it (SkyBehind) from FOG_START to FOG_END, well inside the grid's reach, so its far
// edge and the cells coming into view there never show (the user's wish: more haze, no land popping up).
constexpr float FOG_START = 8000.0f;
constexpr float FOG_END = 0.72f * FARTHEST;

// The bloom: what is brighter than BLOOM_THRESHOLD spreads a glow BLOOM_STRENGTH strong. The scene is drawn a second
// time, small, for its light (scene/bloom.hpp): drawn into a 1280 x 720 texture and copied to the screen, the frame
// cost the 1.6 some 10 ms more (2026-12-06).
constexpr float BLOOM_THRESHOLD = 0.8f;
constexpr float BLOOM_STRENGTH = 0.55f;
bool bloomReady = false;

GLuint firstSlopeTexture = 0;   // the first wave's share of the normal, along its axis, and of the height
GLuint secondSlopeTexture = 0;  // the second wave's, and the normal's upright part
GLuint rippleTexture = 0;       // the ripples' tilt and glowing crests, a tiling normal map
GLuint detailTexture = 0;       // the fine relief's tilt, a tiling normal map
GLuint planetTexture = 0;       // the planet's face
GLuint planetGlowTexture = 0;   // the atmosphere's glow round it
GLuint moteTexture = 0;         // a mote's soft dot

// The view: the 1993 framing (horizon row and field) over the 16:9 screen, lowered by a share of its height, rolled and
// pitched as the camera banks and climbs (TurnToHeading turns it to the camera's heading). The picture is lowered in
// the projection, not by moving the viewport below the screen: a viewport reaching below the bloom's framebuffer object
// shifted the next frame's sky and clears with it (seen in xemu, 2026-12-06). The viewport is the caller's: the screen's,
// or the bloom's small target for its light.
void SetUpView(const Camera &camera, float lowered)
{
    constexpr double nearest = 100.0;
    double top = nearest * HORIZON_ROW * ROW_SLOPE;
    double bottom = -nearest * (VIEW_ROWS - HORIZON_ROW) * ROW_SLOPE;
    double right = (top - bottom) * 0.5 * SCREEN_WIDTH / SCREEN_HEIGHT;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glTranslatef(0.0f, -2.0f * lowered, 0.0f);
    glFrustum(-right, right, bottom, top, nearest, 70000.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotatef(camera.roll * 180.0f / PI, 0.0f, 0.0f, 1.0f);
    glRotatef(camera.pitch * 180.0f / PI, 1.0f, 0.0f, 0.0f);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

// Turns the view to the camera's heading, after SetUpView's roll and pitch.
void TurnToHeading(const Camera &camera)
{
    glRotatef(camera.heading * 180.0f / PI, 0.0f, 1.0f, 0.0f);
}

// A ring of light round a disc half the texture across, fading outwards; alpha its light.
GLuint MakePlanetGlowTexture()
{
    constexpr int size = 128;
    std::vector<GLubyte> texels(static_cast<size_t>(size * size * 2));
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float across = (static_cast<float>(x) + 0.5f) / (size / 2) - 1.0f;
            float down = (static_cast<float>(y) + 0.5f) / (size / 2) - 1.0f;
            float distance = std::sqrt(across * across + down * down);
            float light = distance < 0.5f ? 1.0f : std::exp(-(distance - 0.5f) * 9.0f) * std::clamp((1.0f - distance) * 8.0f, 0.0f, 1.0f);
            GLubyte *texel = &texels[static_cast<size_t>((y * size + x) * 2)];
            texel[0] = 255;
            texel[1] = static_cast<GLubyte>(255.0f * light);
        }
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, size, size, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    return texture;
}

// A quad facing the eye along middle, distance away, reach to each side along right and up, textured corner to corner.
void DrawFacingQuad(Vector3 middle, Vector3 right, Vector3 up, float distance, float reach)
{
    Vector3 centre = middle * distance;
    Vector3 across = right * reach;
    Vector3 upward = up * reach;
    const float corners[4][2] = {{-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}};
    glBegin(GL_QUADS);
    for (const auto &corner : corners) {
        Vector3 point = centre + across * corner[0] + upward * corner[1];
        glTexCoord2f(0.5f + 0.5f * corner[0], 0.5f - 0.5f * corner[1]);
        glVertex3f(point.x, point.y, point.z);
    }
    glEnd();
}

// The planet, light bright (0 to 1): its atmosphere's glow, then its face over it.
void DrawPlanet(float light)
{
    const PlanetFrame &planet = PLANET;
    constexpr float distance = 900.0f;
    float reach = distance * std::tan(PLANET_RADIUS);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glBindTexture(GL_TEXTURE_2D, planetGlowTexture);
    glColor4f(1.0f * light, 0.62f * light, 0.30f * light, 0.55f * PLANET_BRIGHTNESS);
    DrawFacingQuad(planet.middle, planet.right, planet.up, distance, 2.0f * reach);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, planetTexture);
    glColor4f(light, light, light, 1.0f);
    DrawFacingQuad(planet.middle, planet.right, planet.up, distance, reach);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The combiners light the land per pixel in six stages (colour; alpha in brackets):
//   0: spare0 = the normal / 2, from the two slope textures   (spare0 = the height above the middle, x 2)
//   1: spare1 = the ripples' and the fine relief's tilts        (spare0 = its square)
//   2: spare0 += spare1                                        (spare0 = its 4th power)
//   3: spare1 = normal . moon
//   4: spare1 = the light, sky light + moon light x spare1     (spare1 = the crest glow: spare0 x (crest lines + soft))
//   5: spare0 = palette x light, spare1 = crest glow x its colour
//   final: (spare0 + spare1) fogged into the haze (the secondary colour) towards the horizon.
void SetUpLandCombiners(Vector3 moon)
{
    auto set = [](GLenum stage, GLenum variable, GLenum input, GLenum mapping) {
        glCombinerInputNV(stage, GL_RGB, variable, input, mapping, GL_RGB);
    };
    auto setAlpha = [](GLenum stage, GLenum variable, GLenum input, GLenum mapping) {
        glCombinerInputNV(stage, GL_ALPHA, variable, input, mapping, GL_ALPHA);
    };
    constexpr GLenum SAME = GL_UNSIGNED_IDENTITY_NV;
    constexpr GLenum ONE = GL_UNSIGNED_INVERT_NV;
    const GLfloat moonColour[4] = {0.5f + 0.5f * moon.x, 0.5f + 0.5f * moon.y, 0.5f + 0.5f * moon.z, 1.0f};
    const GLfloat ripple[4] = {RIPPLE_STRENGTH, RIPPLE_STRENGTH, RIPPLE_STRENGTH, 1.0f};
    const GLfloat moonLight[4] = {MOON_LIGHT[0], MOON_LIGHT[1], MOON_LIGHT[2], SOFT_CREST_GLOW};
    glEnable(GL_REGISTER_COMBINERS_NV);
    glEnable(GL_PER_STAGE_CONSTANTS_NV);
    glCombinerParameteriNV(GL_NUM_GENERAL_COMBINERS_NV, 6);
    // 0: the normal from the waves; the height, its upper half stretched to 0 to 1.
    set(GL_COMBINER0_NV, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, GL_EXPAND_NORMAL_NV);
    set(GL_COMBINER0_NV, GL_VARIABLE_B_NV, GL_ZERO, ONE);
    set(GL_COMBINER0_NV, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, GL_EXPAND_NORMAL_NV);
    set(GL_COMBINER0_NV, GL_VARIABLE_D_NV, GL_ZERO, ONE);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    setAlpha(GL_COMBINER0_NV, GL_VARIABLE_A_NV, GL_TEXTURE0_ARB, SAME);
    setAlpha(GL_COMBINER0_NV, GL_VARIABLE_B_NV, GL_ZERO, ONE);
    setAlpha(GL_COMBINER0_NV, GL_VARIABLE_C_NV, GL_TEXTURE1_ARB, SAME);
    setAlpha(GL_COMBINER0_NV, GL_VARIABLE_D_NV, GL_ZERO, ONE);
    glCombinerOutputNV(GL_COMBINER0_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_SCALE_BY_TWO_NV, GL_BIAS_BY_NEGATIVE_ONE_HALF_NV,
                       GL_FALSE, GL_FALSE, GL_FALSE);
    // 1: the ripples' and the fine relief's tilts; the height squared (below the middle, 0).
    const GLfloat detail[4] = {DETAIL_STRENGTH, DETAIL_STRENGTH, DETAIL_STRENGTH, 1.0f};
    glCombinerStageParameterfvNV(GL_COMBINER1_NV, GL_CONSTANT_COLOR0_NV, ripple);
    glCombinerStageParameterfvNV(GL_COMBINER1_NV, GL_CONSTANT_COLOR1_NV, detail);
    set(GL_COMBINER1_NV, GL_VARIABLE_A_NV, GL_TEXTURE2_ARB, GL_EXPAND_NORMAL_NV);
    set(GL_COMBINER1_NV, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, SAME);
    set(GL_COMBINER1_NV, GL_VARIABLE_C_NV, GL_TEXTURE3_ARB, GL_EXPAND_NORMAL_NV);
    set(GL_COMBINER1_NV, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR1_NV, SAME);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    setAlpha(GL_COMBINER1_NV, GL_VARIABLE_A_NV, GL_SPARE0_NV, SAME);
    setAlpha(GL_COMBINER1_NV, GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME);
    glCombinerOutputNV(GL_COMBINER1_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // 2: the normal with its tilts; the height's 4th power.
    set(GL_COMBINER2_NV, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_SIGNED_IDENTITY_NV);
    set(GL_COMBINER2_NV, GL_VARIABLE_B_NV, GL_ZERO, ONE);
    set(GL_COMBINER2_NV, GL_VARIABLE_C_NV, GL_SPARE1_NV, GL_SIGNED_IDENTITY_NV);
    set(GL_COMBINER2_NV, GL_VARIABLE_D_NV, GL_ZERO, ONE);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE0_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    setAlpha(GL_COMBINER2_NV, GL_VARIABLE_A_NV, GL_SPARE0_NV, SAME);
    setAlpha(GL_COMBINER2_NV, GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME);
    glCombinerOutputNV(GL_COMBINER2_NV, GL_ALPHA, GL_SPARE0_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // 3: the light's dot product.
    glCombinerStageParameterfvNV(GL_COMBINER3_NV, GL_CONSTANT_COLOR0_NV, moonColour);
    set(GL_COMBINER3_NV, GL_VARIABLE_A_NV, GL_SPARE0_NV, GL_SIGNED_IDENTITY_NV);
    set(GL_COMBINER3_NV, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, GL_EXPAND_NORMAL_NV);
    glCombinerOutputNV(GL_COMBINER3_NV, GL_RGB, GL_SPARE1_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_SCALE_BY_TWO_NV, GL_NONE, GL_TRUE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER3_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // 4: the light; the crest glow, along the ripples' crests and a little all over the crests.
    glCombinerStageParameterfvNV(GL_COMBINER4_NV, GL_CONSTANT_COLOR0_NV, moonLight);
    glCombinerStageParameterfvNV(GL_COMBINER4_NV, GL_CONSTANT_COLOR1_NV, SKY_LIGHT);
    set(GL_COMBINER4_NV, GL_VARIABLE_A_NV, GL_SPARE1_NV, SAME);
    set(GL_COMBINER4_NV, GL_VARIABLE_B_NV, GL_CONSTANT_COLOR0_NV, SAME);
    set(GL_COMBINER4_NV, GL_VARIABLE_C_NV, GL_CONSTANT_COLOR1_NV, SAME);
    set(GL_COMBINER4_NV, GL_VARIABLE_D_NV, GL_ZERO, ONE);
    glCombinerOutputNV(GL_COMBINER4_NV, GL_RGB, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    setAlpha(GL_COMBINER4_NV, GL_VARIABLE_A_NV, GL_SPARE0_NV, SAME);
    setAlpha(GL_COMBINER4_NV, GL_VARIABLE_B_NV, GL_TEXTURE2_ARB, SAME);
    setAlpha(GL_COMBINER4_NV, GL_VARIABLE_C_NV, GL_SPARE0_NV, SAME);
    setAlpha(GL_COMBINER4_NV, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, SAME);
    glCombinerOutputNV(GL_COMBINER4_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_SPARE1_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // 5: the palette lit; the crest glow in its colour.
    glCombinerStageParameterfvNV(GL_COMBINER5_NV, GL_CONSTANT_COLOR0_NV, CREST_GLOW);
    set(GL_COMBINER5_NV, GL_VARIABLE_A_NV, GL_PRIMARY_COLOR_NV, SAME);
    set(GL_COMBINER5_NV, GL_VARIABLE_B_NV, GL_SPARE1_NV, SAME);
    glCombinerInputNV(GL_COMBINER5_NV, GL_RGB, GL_VARIABLE_C_NV, GL_SPARE1_NV, SAME, GL_ALPHA);
    set(GL_COMBINER5_NV, GL_VARIABLE_D_NV, GL_CONSTANT_COLOR0_NV, SAME);
    glCombinerOutputNV(GL_COMBINER5_NV, GL_RGB, GL_SPARE0_NV, GL_SPARE1_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    glCombinerOutputNV(GL_COMBINER5_NV, GL_ALPHA, GL_DISCARD_NV, GL_DISCARD_NV, GL_DISCARD_NV, GL_NONE, GL_NONE, GL_FALSE, GL_FALSE, GL_FALSE);
    // Final: fog x (spare0 + spare1) + (1 - fog) x the haze.
    glFinalCombinerInputNV(GL_VARIABLE_E_NV, GL_SPARE1_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_F_NV, GL_FOG, SAME, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_A_NV, GL_FOG, SAME, GL_ALPHA);
    glFinalCombinerInputNV(GL_VARIABLE_B_NV, GL_SPARE0_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_C_NV, GL_SECONDARY_COLOR_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_D_NV, GL_E_TIMES_F_NV, SAME, GL_RGB);
    glFinalCombinerInputNV(GL_VARIABLE_G_NV, GL_ZERO, ONE, GL_ALPHA);
}

// Binds texture (of target) to unit with its coordinates (size floats at coordinates in each LandVertex).
// Sends this frame's grid to the next of the land's buffer objects, which DrawLand then draws from.
void UploadLand()
{
    if (landVertices.empty())
        return;
    landBufferDrawn = 1 - landBufferDrawn;
    size_t bytes = landVertices.size() * sizeof(LandVertex);
    GLuint &buffer = landBuffers[landBufferDrawn];
    if (buffer == 0)
        glGenBuffers(1, &buffer);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    if (landBufferBytes[landBufferDrawn] < bytes) {
        // Room for a little more than this frame's, so it is seldom made again.
        landBufferBytes[landBufferDrawn] = bytes + bytes / 4;
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(landBufferBytes[landBufferDrawn]), nullptr, GL_STREAM_DRAW);
    }
    glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(bytes), landVertices.data());
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// A field of LandVertex as a pointer into the land's buffer object.
const void *LandField(size_t offset)
{
    return reinterpret_cast<const void *>(offset);
}

void BindLandTexture(GLenum unit, GLenum target, GLuint texture, int size, const void *coordinates)
{
    glActiveTexture(unit);
    glBindTexture(target, texture);
    glEnable(target);
    glClientActiveTexture(unit);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glTexCoordPointer(size, GL_FLOAT, sizeof(LandVertex), coordinates);
}

void UnbindLandTexture(GLenum unit, GLenum target)
{
    glActiveTexture(unit);
    glDisable(target);
    glClientActiveTexture(unit);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
}

// The landscape: the palette by height lit per pixel, glowing on its crests and fading into the haze.
void DrawLand()
{
    if (landTriangles.empty())
        return;
    SetUpLandCombiners(DirectionOver(MOON_HEADING, MOON_ELEVATION));
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, FOG_START);
    glFogf(GL_FOG_END, FOG_END);
    glBindBuffer(GL_ARRAY_BUFFER, landBuffers[landBufferDrawn]);
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(LandVertex), LandField(offsetof(LandVertex, position)));
    glEnableClientState(GL_COLOR_ARRAY);
    glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(LandVertex), LandField(offsetof(LandVertex, colour)));
    glEnableClientState(GL_SECONDARY_COLOR_ARRAY);
    glSecondaryColorPointer(3, GL_FLOAT, sizeof(LandVertex), LandField(offsetof(LandVertex, haze)));
    BindLandTexture(GL_TEXTURE0, GL_TEXTURE_2D, firstSlopeTexture, 1, LandField(offsetof(LandVertex, firstWave)));
    BindLandTexture(GL_TEXTURE1, GL_TEXTURE_2D, secondSlopeTexture, 1, LandField(offsetof(LandVertex, secondWave)));
    BindLandTexture(GL_TEXTURE2, GL_TEXTURE_2D, rippleTexture, 2, LandField(offsetof(LandVertex, ripples)));
    BindLandTexture(GL_TEXTURE3, GL_TEXTURE_2D, detailTexture, 2, LandField(offsetof(LandVertex, detail)));
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDrawRangeElements(GL_TRIANGLES, 0, static_cast<GLuint>(landVertices.size() - 1), static_cast<GLsizei>(landTriangles.size()),
                        GL_UNSIGNED_SHORT, landTriangles.data());
    UnbindLandTexture(GL_TEXTURE3, GL_TEXTURE_2D);
    UnbindLandTexture(GL_TEXTURE2, GL_TEXTURE_2D);
    UnbindLandTexture(GL_TEXTURE1, GL_TEXTURE_2D);
    UnbindLandTexture(GL_TEXTURE0, GL_TEXTURE_2D);
    glActiveTexture(GL_TEXTURE0);
    glClientActiveTexture(GL_TEXTURE0);
    glDisableClientState(GL_SECONDARY_COLOR_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDisable(GL_PER_STAGE_CONSTANTS_NV);
    glDisable(GL_REGISTER_COMBINERS_NV);
    glDisable(GL_FOG);
}

// --- The mist

// Low mist lies in the valleys: MIST_COUNT soft banks scattered over a square MIST_SPAN bytes a side that wraps round the
// camera (its middle MIST_AHEAD of the span ahead), anchored to the land and drifting slowly over it with the wind,
// MIST_DRIFT bytes a second along x and y. Each is a cloudy sheet standing on the ground and facing the camera, MIST_WIDTH
// wide and MIST_TALL as tall as wide, clearest at a quarter of its height and fading out at its foot (so it never shows
// where it meets the ground) and its top. It shows only where it lies low, fading out over the crests, and fades near the
// camera as it flies through it and far off into the haze. It is lit by the nebula's violet.
constexpr int MIST_COUNT = 120;
constexpr float MIST_SPAN = 36864.0f;
constexpr float MIST_AHEAD = 0.35f;
constexpr float MIST_DRIFT[2] = {140.0f, 70.0f};
constexpr float MIST_WIDTH[2] = {3500.0f, 7500.0f};
constexpr float MIST_TALL = 0.28f;
constexpr GLfloat MIST_COLOUR[3] = {0.44f, 0.40f, 0.78f};
constexpr float MIST_OPACITY = 0.8f;
// The field's heights (units) below which mist shows fully, and above which it is gone.
constexpr float MIST_LOW = -30.0f;
constexpr float MIST_HIGH = 45.0f;

// A sheet's corners: place, texture coordinates and colour, two quads stacked.
struct MistCorner {
    float position[3];
    float texture[2];
    float colour[4];
};

std::vector<MistCorner> mistCorners;
GLuint mistTexture = 0;

// The mist round camera, seconds into the part, as bright as light (0 to 1), farthest first.
void BuildMist(const Camera &camera, double seconds, float light)
{
    struct Sheet {
        float distance;
        Vector3 foot;
        float width;
        float opacity;
        bool flipped;
    };
    std::array<Sheet, MIST_COUNT> sheets{};
    int shown = 0;
    float sine = std::sin(camera.heading);
    float cosine = std::cos(camera.heading);
    double middleX = camera.x + sine * MIST_AHEAD * MIST_SPAN;
    double middleY = camera.y + cosine * MIST_AHEAD * MIST_SPAN;
    double drift = std::fmod(seconds, 1000.0);
    for (int sheet = 0; sheet < MIST_COUNT; sheet++) {
        auto seed = static_cast<uint32_t>(10000 + sheet * 4);
        double x = render::ScatterRandom(seed) * MIST_SPAN + MIST_DRIFT[0] * drift;
        double y = render::ScatterRandom(seed + 1) * MIST_SPAN + MIST_DRIFT[1] * drift;
        x += MIST_SPAN * std::floor((middleX - x) / MIST_SPAN + 0.5);
        y += MIST_SPAN * std::floor((middleY - y) / MIST_SPAN + 0.5);
        auto aside = static_cast<float>(x - camera.x);
        auto ahead = static_cast<float>(y - camera.y);
        float forward = aside * sine + ahead * cosine;
        float across = aside * cosine - ahead * sine;
        float width = MIST_WIDTH[0] + (MIST_WIDTH[1] - MIST_WIDTH[0]) * render::ScatterRandom(seed + 2);
        if (forward < -width || forward > FARTHEST || std::fabs(across) > VIEW_SIDE_SLOPE * forward + width)
            continue;
        float ground = GroundAt(x, y);
        float low = std::clamp((MIST_HIGH - ground) / (MIST_HIGH - MIST_LOW), 0.0f, 1.0f);
        float distance = std::sqrt(aside * aside + ahead * ahead);
        float nearFade = std::clamp((distance - 0.3f * width) / width, 0.0f, 1.0f);
        float farFade = std::clamp((FOG_END - distance) / (FOG_END - FOG_START), 0.0f, 1.0f);
        float opacity = MIST_OPACITY * light * low * nearFade * farFade;
        if (opacity <= 0.01f)
            continue;
        Vector3 foot{aside, ground * HEIGHT_SCALE - camera.height - 0.12f * width * MIST_TALL, -ahead};
        sheets[static_cast<size_t>(shown++)] = Sheet{distance, foot, width, opacity, render::ScatterRandom(seed + 3) < 0.5f};
    }
    std::sort(sheets.begin(), sheets.begin() + shown, [](const Sheet &a, const Sheet &b) {
        return a.distance > b.distance;
    });
    mistCorners.clear();
    for (int index = 0; index < shown; index++) {
        const Sheet &sheet = sheets[static_cast<size_t>(index)];
        // Square to the line of sight across the ground, upright.
        Vector3 side = xodk::math::Normalize(Vector3{-sheet.foot.z, 0.0f, sheet.foot.x}) * (0.5f * sheet.width);
        float tall = sheet.width * MIST_TALL;
        const float rows[3] = {0.0f, 0.25f, 1.0f};
        const float fade[3] = {0.0f, 1.0f, 0.0f};
        for (int band = 0; band < 2; band++) {
            const int order[4][2] = {{band, 0}, {band, 1}, {band + 1, 1}, {band + 1, 0}};
            for (const auto &corner : order) {
                float along = corner[1] == 0 ? -1.0f : 1.0f;
                Vector3 point = sheet.foot + side * along + Vector3{0.0f, tall * rows[corner[0]], 0.0f};
                MistCorner made{};
                made.position[0] = point.x;
                made.position[1] = point.y;
                made.position[2] = point.z;
                made.texture[0] = (corner[1] == 0) != sheet.flipped ? 0.0f : 1.0f;
                made.texture[1] = 1.0f - rows[corner[0]];
                made.colour[0] = MIST_COLOUR[0];
                made.colour[1] = MIST_COLOUR[1];
                made.colour[2] = MIST_COLOUR[2];
                made.colour[3] = sheet.opacity * fade[corner[0]];
                mistCorners.push_back(made);
            }
        }
    }
}

// The mist, behind the land where the land is nearer, blended over it.
void DrawMist()
{
    if (mistCorners.empty())
        return;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mistTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    const MistCorner *first = mistCorners.data();
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(MistCorner), first->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(MistCorner), first->texture);
    glColorPointer(4, GL_FLOAT, sizeof(MistCorner), first->colour);
    glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(mistCorners.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// --- The motes

// Glowing motes hang over the land, MOTE_COUNT of them scattered over a square MOTE_SPAN bytes a side that wraps round
// the camera (its middle MOTE_AHEAD of the span ahead), MOTE_LIFT_LOW to MOTE_LIFT_HIGH above the ground; they streak
// past as the camera flies, each a soft dot stretched along the flight, MOTE_TRAIL long and MOTE_WIDTH wide, fading
// out near the camera and into the haze.
constexpr int MOTE_COUNT = 200;
constexpr float MOTE_SPAN = 24576.0f;
constexpr float MOTE_AHEAD = 0.4f;
constexpr float MOTE_LIFT_LOW = 120.0f;
constexpr float MOTE_LIFT_HIGH = 1100.0f;
constexpr float MOTE_TRAIL = 1100.0f;
constexpr float MOTE_WIDTH = 26.0f;

// A streak's four corners: place, texture coordinates and colour.
struct MoteCorner {
    float position[3];
    float texture[2];
    float colour[4];
};

std::vector<MoteCorner> moteCorners;

// The motes round camera, as bright as light (0 to 1).
void BuildMotes(const Camera &camera, float light)
{
    moteCorners.clear();
    float sine = std::sin(camera.heading);
    float cosine = std::cos(camera.heading);
    float axisSine = std::sin(SECOND_AXIS_ANGLE);
    float axisCosine = std::cos(SECOND_AXIS_ANGLE);
    // The trail points back along the flight (where each mote came from, as the camera sees it), on the ground's plane.
    Vector3 trail = xodk::math::Normalize(Vector3{sine, camera.climb, -cosine}) * MOTE_TRAIL;
    double middleX = camera.x + sine * MOTE_AHEAD * MOTE_SPAN;
    double middleY = camera.y + cosine * MOTE_AHEAD * MOTE_SPAN;
    for (int mote = 0; mote < MOTE_COUNT; mote++) {
        auto seed = static_cast<uint32_t>(mote * 4);
        double x = render::ScatterRandom(seed) * MOTE_SPAN;
        double y = render::ScatterRandom(seed + 1) * MOTE_SPAN;
        // The copy of the mote nearest the middle.
        x += MOTE_SPAN * std::floor((middleX - x) / MOTE_SPAN + 0.5);
        y += MOTE_SPAN * std::floor((middleY - y) / MOTE_SPAN + 0.5);
        auto aside = static_cast<float>(x - camera.x);
        auto ahead = static_cast<float>(y - camera.y);
        float forward = aside * sine + ahead * cosine;
        float across = aside * cosine - ahead * sine;
        if (forward < 200.0f || forward > FARTHEST || std::fabs(across) > VIEW_SIDE_SLOPE * forward)
            continue;
        auto alongFirst = static_cast<float>(std::fmod(x, static_cast<double>(FIELD_SPAN)));
        auto alongSecond = static_cast<float>(std::fmod(axisCosine * y - axisSine * x, static_cast<double>(FIELD_SPAN)));
        float lift = MOTE_LIFT_LOW + (MOTE_LIFT_HIGH - MOTE_LIFT_LOW) * render::ScatterRandom(seed + 2);
        float height = HeightAt(alongFirst, alongSecond) * HEIGHT_SCALE - camera.height + lift;
        Vector3 head{aside, height, -ahead};
        Vector3 tail = head + trail;
        // Across the streak, square to it and to the line of sight.
        Vector3 side = xodk::math::Cross(trail, head);
        side = side * (MOTE_WIDTH / xodk::math::Length(side));
        float nearFade = std::clamp((forward - 200.0f) / 1500.0f, 0.0f, 1.0f);
        float farFade = std::clamp((FOG_END - forward) / (FOG_END - FOG_START), 0.0f, 1.0f);
        float brightness = light * nearFade * farFade * (0.45f + 0.55f * render::ScatterRandom(seed + 3));
        bool violet = (mote % 3) == 0;
        float red = violet ? 0.55f : 0.18f;
        float green = violet ? 0.30f : 0.62f;
        float blue = 1.0f;
        Vector3 front = head - trail * 0.3f;
        const Vector3 corners[4] = {front - side, front + side, tail + side, tail - side};
        const float along[4] = {0.0f, 0.0f, 1.0f, 1.0f};
        const float acrossTexture[4] = {0.0f, 1.0f, 1.0f, 0.0f};
        const float fade[4] = {1.0f, 1.0f, 0.0f, 0.0f};
        for (int corner = 0; corner < 4; corner++) {
            MoteCorner made{};
            made.position[0] = corners[corner].x;
            made.position[1] = corners[corner].y;
            made.position[2] = corners[corner].z;
            made.texture[0] = along[corner];
            made.texture[1] = acrossTexture[corner];
            made.colour[0] = red * brightness;
            made.colour[1] = green * brightness;
            made.colour[2] = blue * brightness;
            made.colour[3] = 0.4f + 0.6f * fade[corner];
            moteCorners.push_back(made);
        }
    }
}

// The motes, tested against the land's depth, added over it.
void DrawMotes()
{
    if (moteCorners.empty())
        return;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, moteTexture);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    const MoteCorner *first = moteCorners.data();
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(MoteCorner), first->position);
    glTexCoordPointer(2, GL_FLOAT, sizeof(MoteCorner), first->texture);
    glColorPointer(4, GL_FLOAT, sizeof(MoteCorner), first->colour);
    glDrawArrays(GL_QUADS, 0, static_cast<GLsizei>(moteCorners.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDepthMask(GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

// The frame seconds into the part: the sky (fading in and out with the land's rise and fall), the planet, then the land
// lowered by a share of the screen's height, and the motes over it.
void DrawScene(const Camera &camera, double seconds, float lowered)
{
    float skyLight = RisingLight(seconds);
    SetUpView(camera, 0.0f);
    if (skyLight > 0.0f) {
        scene::DrawNebulaSky(camera.heading, seconds, skyLight);
        TurnToHeading(camera);
        DrawPlanet(skyLight);
    }
    SetUpView(camera, lowered);
    TurnToHeading(camera);
    DrawLand();
    DrawMist();
    DrawMotes();
}

}  // namespace

namespace parts {

void PrepareSineField()
{
    if (prepared)
        return;
    prepared = true;
    static_cast<void>(demo::preparation::RunInBackground(Prepare));
    // What the worker worked out, made textures between frames, a few a frame (made at the start, they held up its
    // first frame on the 1.6).
    static_cast<void>(demo::preparation::RunBetweenFrames([] {
        firstSlopeTexture = MakeTexture(firstSlopeTexels.data(), SLOPE_TEXELS, 1);
        secondSlopeTexture = MakeTexture(secondSlopeTexels.data(), SLOPE_TEXELS, 1);
        firstSlopeTexels = std::vector<GLubyte>();
        secondSlopeTexels = std::vector<GLubyte>();
        planetGlowTexture = MakePlanetGlowTexture();
        moteTexture = render::MakeSoftDotTexture(32);
    }));
    static_cast<void>(demo::preparation::RunBetweenFrames([] {
        rippleTexture = MakeTexture(rippleTexels.data(), RIPPLE_TEXELS, RIPPLE_TEXELS);
        detailTexture = MakeTexture(detailTexels.data(), DETAIL_TEXELS, DETAIL_TEXELS);
        rippleTexels = std::vector<GLubyte>();
        detailTexels = std::vector<GLubyte>();
    }));
    preparedTicket = demo::preparation::RunBetweenFrames([] {
        planetTexture = render::UploadCompressed(planetBlocks);
        glBindTexture(GL_TEXTURE_2D, 0);
        planetBlocks = render::CompressedTexels{};
        glGenTextures(1, &mistTexture);
        glBindTexture(GL_TEXTURE_2D, mistTexture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_GENERATE_MIPMAP, GL_TRUE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, MIST_TEXELS, MIST_TEXELS, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, mistTexels.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        mistTexels = std::vector<GLubyte>();
    });
}

void StartSineField()
{
    PrepareSineField();
    demo::preparation::Finish(preparedTicket);
    // The sky here: PLZPART, which may play while this part prepares, has the nebula sky of its own until it stops.
    scene::StartNebulaSky(SKY);
    scene::UploadCompressedNebula(nebulaBlocks);
    nebulaBlocks = std::vector<render::CompressedTexels>();
    bloomReady = scene::CreateLightBloom();
    if (!bloomReady)
        xodk::debug::output::Print("3DSINFLD: no bloom\n");
    // The next part's picture takes a moment to read: here the land is still below the screen.
    PreloadJellyPicture();
}

void DrawSineField(const demo::PartTime &time)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    if (!wavesLoaded) {
        glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }
    Camera camera = CameraAt(time.seconds - FLIGHT_START);
    auto lowered = static_cast<float>(LoweredRows(time.seconds) / VIEW_ROWS);
    BuildLand(camera, time.seconds);
    BuildMist(camera, time.seconds, RisingLight(time.seconds));
    BuildMotes(camera, RisingLight(time.seconds));
    UploadLand();
    // The last moments: the scene drawn into the handover's texture (render/frame_handover.hpp), JPLOGO's storm as its
    // first frame will show it on the screen, and the scene laid over it, fading.
    // JPLOGO's start, queued between frames well before the dissolve into it, once this part's own first frames are past
    // (queued at its start, those steps made its first second stutter on the 1.6).
    if (time.seconds > JELLY_AHEAD_SECONDS)
        QueueJellyStart();
    double left = time.length - time.seconds;
    if (left < DISSOLVE_SECONDS && render::BeginHandover()) {
        DrawScene(camera, time.seconds, lowered);
        render::EndHandover();
        if (!parts::DrawJellyAhead(-left)) {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            render::DrawHandover(1.0f);
            return;
        }
        auto share = static_cast<float>(left / DISSOLVE_SECONDS);
        render::DrawHandover(share * share * (3.0f - 2.0f * share));
        return;
    }
    // The scene small first, for the bloom's light, then on the screen with the glow added.
    if (bloomReady) {
        scene::BeginBloomLight();
        DrawScene(camera, time.seconds, lowered);
        scene::MakeBloomLight(BLOOM_THRESHOLD, BLOOM_STRENGTH);
    }
    glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    DrawScene(camera, time.seconds, lowered);
    if (bloomReady)
        scene::AddBloomLight();
}

void StopSineField()
{
    demo::preparation::Finish(preparedTicket);
    prepared = false;
    const GLuint textures[8] = {firstSlopeTexture, secondSlopeTexture, rippleTexture, planetTexture, planetGlowTexture, moteTexture, mistTexture,
                                detailTexture};
    glDeleteTextures(8, textures);
    detailTexture = 0;
    mistTexture = 0;
    firstSlopeTexture = 0;
    secondSlopeTexture = 0;
    rippleTexture = 0;
    planetTexture = 0;
    planetGlowTexture = 0;
    moteTexture = 0;
    scene::StopNebulaSky();
    if (bloomReady)
        scene::DestroyBloom();
    bloomReady = false;
    landVertices = std::vector<LandVertex>();
    glDeleteBuffers(2, landBuffers.data());
    landBuffers = {0, 0};
    landBufferBytes = {0, 0};
    landBufferDrawn = 0;
    landTriangles = std::vector<GLushort>();
    moteCorners = std::vector<MoteCorner>();
    mistCorners = std::vector<MistCorner>();
    path = std::vector<PathPoint>();
    firstWave = std::vector<float>();
    secondWave = std::vector<float>();
    firstSlope = std::vector<float>();
    secondSlope = std::vector<float>();
    mistTexels = std::vector<GLubyte>();
    nebulaBlocks = std::vector<render::CompressedTexels>();
    rippleTexels = std::vector<GLubyte>();
    planetBlocks = render::CompressedTexels{};
}

}  // namespace parts
