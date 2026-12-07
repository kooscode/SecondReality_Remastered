// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The deep-space sky (nebula_sky.hpp): the nebula worked out per texel of a cube map from noise in space (no seams), the
// stars as point sprites in three layers, and the bright stars as larger sprites of a glow with four spikes.

#include "scene/nebula_sky.hpp"

#include <GL/glext.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

#include "render/compressed_texture.hpp"
#include "render/noise.hpp"
#include "render/sprites.hpp"

namespace scene {

namespace {

using xodk::math::Vector3;

constexpr float PI = std::numbers::pi_v<float>;

// The look the sky was started with.
NebulaLook look{};

// --- The nebula

GLuint nebulaTexture = 0;         // the nebula, a cube map
std::vector<uint8_t> faceTexels;  // the face DrawNebulaRows is drawing
int nebulaFace = 0;               // the face and row DrawNebulaRows draws next
int nebulaRow = 0;

// The nebula's colour on face (the cube map's order) at row and column, finished by the sky's look, into texel (RGB).
void DrawTexel(const NebulaLook &sky, int face, int row, int column, uint8_t *texel)
{
    float t = 2.0f * (static_cast<float>(row) + 0.5f) / NEBULA_SIZE - 1.0f;
    float s = 2.0f * (static_cast<float>(column) + 0.5f) / NEBULA_SIZE - 1.0f;
    // Each face's direction for (s, t), as the cube map's faces are laid out.
    const Vector3 directions[6] = {{1.0f, -t, -s}, {-1.0f, -t, s}, {s, 1.0f, t}, {s, -1.0f, -t}, {s, -t, 1.0f}, {-s, -t, -1.0f}};
    Vector3 direction = xodk::math::Normalize(directions[face]);
    Vector3 colour{0.0f, 0.0f, 0.0f};
    if (sky.cloudsBelowHorizon || direction.y >= 0.0f)
        colour = NebulaColour(sky, direction);
    if (sky.finish != nullptr)
        colour = sky.finish(direction, colour);
    texel[0] = static_cast<uint8_t>(255.0f * std::clamp(colour.x, 0.0f, 1.0f));
    texel[1] = static_cast<uint8_t>(255.0f * std::clamp(colour.y, 0.0f, 1.0f));
    texel[2] = static_cast<uint8_t>(255.0f * std::clamp(colour.z, 0.0f, 1.0f));
}

void UploadFace(int face, const uint8_t *texels)
{
    glBindTexture(GL_TEXTURE_CUBE_MAP, nebulaTexture);
    glTexImage2D(static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), 0, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, NEBULA_SIZE, NEBULA_SIZE, 0, GL_RGB,
                 GL_UNSIGNED_BYTE, texels);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
}

// --- The stars

// The star layers: how many stars each, their sizes in pixels, how bright, and how much faster than the sky each turns.
struct StarLayer {
    int count;
    float size;
    float brightness;
    float drift;
};

constexpr StarLayer STAR_LAYERS[3] = {{1800, 3.0f, 0.9f, 1.0f}, {600, 4.5f, 1.0f, 1.6f}, {160, 6.5f, 1.0f, 2.4f}};
constexpr int BRIGHT_STARS = 40;
constexpr int SPIKE_SIZE = 64;

struct StarVertex {
    float position[3];
    float colour[4];
};

std::array<std::vector<StarVertex>, 3> starLayers;
std::vector<StarVertex> brightStars;
GLuint spikeTexture = 0;  // a bright star's glow and spikes
GLuint starTexture = 0;   // a star's soft dot

// A bright star's sprite: a soft glow round a hot core and four thin spikes, white; alpha its light.
GLuint MakeSpikeTexture()
{
    std::vector<GLubyte> texels(static_cast<size_t>(SPIKE_SIZE * SPIKE_SIZE * 2));
    for (int y = 0; y < SPIKE_SIZE; y++) {
        for (int x = 0; x < SPIKE_SIZE; x++) {
            float across = (static_cast<float>(x) + 0.5f) / (SPIKE_SIZE / 2) - 1.0f;
            float down = (static_cast<float>(y) + 0.5f) / (SPIKE_SIZE / 2) - 1.0f;
            float distance = std::sqrt(across * across + down * down);
            float glow = std::exp(-distance * distance * 30.0f) + 0.25f * std::exp(-distance * distance * 6.0f);
            float spikes = std::exp(-std::fabs(across) * 60.0f) * (1.0f - std::fabs(down)) + std::exp(-std::fabs(down) * 60.0f) * (1.0f - std::fabs(across));
            float light = std::clamp(glow + 0.7f * spikes * (1.0f - std::min(distance, 1.0f)), 0.0f, 1.0f);
            GLubyte *texel = &texels[static_cast<size_t>((y * SPIKE_SIZE + x) * 2)];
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
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, SPIKE_SIZE, SPIKE_SIZE, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, texels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

// The stars, scattered evenly over the sky (a fixed seed), white to faintly blue or gold, more of them along the band.
void MakeStars()
{
    uint32_t seed = 12345u;
    auto random = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.0f;
    };
    auto direction = [&random]() {
        for (;;) {
            Vector3 way{2.0f * random() - 1.0f, 2.0f * random() - 1.0f, 2.0f * random() - 1.0f};
            float length = xodk::math::Length(way);
            if (length > 0.1f && length <= 1.0f) {
                way = way / length;
                // Half the stars are drawn toward the band.
                if (random() < 0.5f || std::fabs(xodk::math::Dot(way, look.band)) < 0.35f)
                    return way;
            }
        }
    };
    auto tint = [&random](float brightness) {
        float warmth = random() * 2.0f - 1.0f;
        float level = brightness * (0.5f + 0.5f * random());
        return std::array<float, 3>{level * (1.0f + 0.15f * warmth), level * (1.0f + 0.05f * warmth), level * (1.0f - 0.15f * warmth)};
    };
    for (size_t layer = 0; layer < starLayers.size(); layer++) {
        starLayers[layer].clear();
        for (int star = 0; star < STAR_LAYERS[layer].count; star++) {
            Vector3 way = direction() * 1000.0f;
            std::array<float, 3> colour = tint(STAR_LAYERS[layer].brightness);
            starLayers[layer].push_back(StarVertex{{way.x, way.y, way.z}, {colour[0], colour[1], colour[2], 1.0f}});
        }
    }
    brightStars.clear();
    for (int star = 0; star < BRIGHT_STARS; star++) {
        Vector3 way = direction() * 1000.0f;
        std::array<float, 3> colour = tint(1.0f);
        brightStars.push_back(StarVertex{{way.x, way.y, way.z}, {colour[0], colour[1], colour[2], 1.0f}});
    }
}

void DrawStarLayer(const std::vector<StarVertex> &stars, GLuint texture, float size)
{
    render::BeginDots(texture, 1000.0f);
    glPointSize(size);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, sizeof(StarVertex), stars.data()->position);
    glColorPointer(4, GL_FLOAT, sizeof(StarVertex), stars.data()->colour);
    glDrawArrays(GL_POINTS, 0, static_cast<GLsizei>(stars.size()));
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_VERTEX_ARRAY);
    render::EndDots();
}

}  // namespace

// --- The nebula

Vector3 NebulaColour(const NebulaLook &sky, Vector3 direction)
{
    auto seed = [&sky](int offset) {
        return sky.seed + offset;
    };
    float band = std::exp(-3.0f * xodk::math::Dot(direction, sky.band) * xodk::math::Dot(direction, sky.band));
    Vector3 point = direction * 2.2f;
    float clouds = render::SpaceNoise(point.x, point.y, point.z, 5, seed(3));
    Vector3 fine = direction * 7.0f;
    float detail = render::SpaceNoise(fine.x, fine.y, fine.z, 3, seed(9));
    float density = std::clamp((0.75f * clouds + 0.25f * detail - 0.3f) / 0.4f, 0.0f, 1.0f);
    density = density * density * (3.0f - 2.0f * density) * (0.3f + 0.7f * band);
    Vector3 tint = direction * 1.6f;
    float hue = std::clamp((render::SpaceNoise(tint.x, tint.y, tint.z, 3, seed(17)) - 0.3f) / 0.4f, 0.0f, 1.0f);
    Vector3 warm = direction * 3.1f;
    float accent = std::clamp((render::SpaceNoise(warm.x, warm.y, warm.z, 3, seed(23)) - 0.55f) / 0.2f, 0.0f, 1.0f) * band;
    Vector3 colour = sky.firstHue + (sky.secondHue - sky.firstHue) * hue;
    colour = colour + (sky.accentHue - colour) * accent;
    float glow = 1.7f * std::pow(density, 1.4f);
    float core = std::clamp((clouds - 0.68f) / 0.22f, 0.0f, 1.0f) * band;
    core = core * core;
    Vector3 lanes = direction * 5.5f;
    float dust = std::clamp((render::SpaceNoise(lanes.x, lanes.y, lanes.z, 4, seed(31)) - 0.53f) / 0.14f, 0.0f, 1.0f) * (0.4f + 0.6f * band);
    float clear = 1.0f - 0.88f * dust;
    return Vector3{(0.008f + glow * colour.x + 1.3f * core) * clear, (0.008f + glow * colour.y + 1.1f * core) * clear,
                   (0.02f + glow * colour.z + 0.95f * core) * clear};
}

void StartNebulaSky(const NebulaLook &nebulaLook)
{
    look = nebulaLook;
    glGenTextures(1, &nebulaTexture);
    glBindTexture(GL_TEXTURE_CUBE_MAP, nebulaTexture);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_GENERATE_MIPMAP, GL_TRUE);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    faceTexels.clear();
    nebulaFace = 0;
    nebulaRow = 0;
    MakeStars();
    spikeTexture = MakeSpikeTexture();
    starTexture = render::MakeSoftDotTexture(32);
}

void StopNebulaSky()
{
    glDeleteTextures(1, &nebulaTexture);
    glDeleteTextures(1, &spikeTexture);
    glDeleteTextures(1, &starTexture);
    nebulaTexture = 0;
    spikeTexture = 0;
    starTexture = 0;
    faceTexels = std::vector<uint8_t>();
    for (std::vector<StarVertex> &layer : starLayers)
        layer = std::vector<StarVertex>();
    brightStars = std::vector<StarVertex>();
}

bool NebulaReady()
{
    return nebulaFace == 6;
}

void DrawNebulaRows(int rows)
{
    for (int done = 0; done < rows && !NebulaReady(); done++) {
        if (faceTexels.empty())
            faceTexels.assign(static_cast<size_t>(NEBULA_SIZE * NEBULA_SIZE * 3), 0);
        for (int column = 0; column < NEBULA_SIZE; column++)
            DrawTexel(look, nebulaFace, nebulaRow, column, &faceTexels[static_cast<size_t>((nebulaRow * NEBULA_SIZE + column) * 3)]);
        nebulaRow++;
        if (nebulaRow < NEBULA_SIZE)
            continue;
        UploadFace(nebulaFace, faceTexels.data());
        nebulaRow = 0;
        nebulaFace++;
    }
    if (NebulaReady())
        faceTexels = std::vector<uint8_t>();
}

void MakeNebulaTexels(const NebulaLook &sky, std::vector<uint8_t> &texels)
{
    constexpr size_t faceSize = NEBULA_SIZE * NEBULA_SIZE * 3;
    texels.assign(6 * faceSize, 0);
    for (int face = 0; face < 6; face++) {
        for (int row = 0; row < NEBULA_SIZE; row++) {
            for (int column = 0; column < NEBULA_SIZE; column++)
                DrawTexel(sky, face, row, column, &texels[face * faceSize + static_cast<size_t>((row * NEBULA_SIZE + column) * 3)]);
        }
    }
}

void UploadNebulaTexels(const std::vector<uint8_t> &texels)
{
    constexpr size_t faceSize = NEBULA_SIZE * NEBULA_SIZE * 3;
    if (texels.size() < 6 * faceSize)
        return;
    for (int face = 0; face < 6; face++)
        UploadFace(face, &texels[face * faceSize]);
    nebulaFace = 6;
    nebulaRow = 0;
    faceTexels = std::vector<uint8_t>();
}

std::vector<render::CompressedTexels> CompressNebulaTexels(const std::vector<uint8_t> &texels)
{
    constexpr size_t faceSize = NEBULA_SIZE * NEBULA_SIZE * 3;
    std::vector<render::CompressedTexels> faces;
    if (texels.size() < 6 * faceSize)
        return faces;
    for (size_t face = 0; face < 6; face++) {
        std::vector<uint8_t> rgba(NEBULA_SIZE * NEBULA_SIZE * 4);
        for (size_t texel = 0; texel < NEBULA_SIZE * NEBULA_SIZE; texel++) {
            const uint8_t *source = &texels[face * faceSize + texel * 3];
            rgba[texel * 4] = source[0];
            rgba[texel * 4 + 1] = source[1];
            rgba[texel * 4 + 2] = source[2];
            rgba[texel * 4 + 3] = 255;
        }
        faces.push_back(render::CompressMipmapped(std::move(rgba), NEBULA_SIZE, NEBULA_SIZE, false));
    }
    return faces;
}

void UploadCompressedNebula(const std::vector<render::CompressedTexels> &faces)
{
    if (faces.size() != 6 || faces[0].levels.empty())
        return;
    glBindTexture(GL_TEXTURE_CUBE_MAP, nebulaTexture);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_GENERATE_MIPMAP, GL_FALSE);
    for (size_t face = 0; face < 6; face++) {
        int side = NEBULA_SIZE;
        for (size_t level = 0; level < faces[face].levels.size(); level++) {
            const std::vector<uint8_t> &blocks = faces[face].levels[level];
            glCompressedTexImage2D(static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face), static_cast<GLint>(level), GL_COMPRESSED_RGB_S3TC_DXT1_EXT, side,
                                   side, 0, static_cast<GLsizei>(blocks.size()), blocks.data());
            side /= 2;
        }
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(faces[0].levels.size()) - 1);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    nebulaFace = 6;
    nebulaRow = 0;
    faceTexels = std::vector<uint8_t>();
}

GLuint NebulaTexture()
{
    return nebulaTexture;
}

// --- Drawing

void TurnNebulaSky(float cameraTurn, double seconds, float drift)
{
    auto time = static_cast<float>(seconds);
    glRotatef(cameraTurn * 180.0f / PI, 0.0f, 1.0f, 0.0f);
    glRotatef(look.sway * std::sin(time * 0.05f), 1.0f, 0.0f, 0.0f);
    glRotatef(look.drift * drift * time + look.startTurn, 0.0f, 1.0f, 0.0f);
}

void UnturnNebulaSky(float cameraTurn, double seconds)
{
    auto time = static_cast<float>(seconds);
    glRotatef(-(look.drift * time + look.startTurn), 0.0f, 1.0f, 0.0f);
    glRotatef(-look.sway * std::sin(time * 0.05f), 1.0f, 0.0f, 0.0f);
    glRotatef(-cameraTurn * 180.0f / PI, 0.0f, 1.0f, 0.0f);
}

void DrawNebulaSky(float cameraTurn, double seconds, float light)
{
    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    TurnNebulaSky(cameraTurn, seconds, 1.0f);
    // The sky box: a cube round the eye, each corner's direction its texture coordinate.
    glEnable(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, nebulaTexture);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glColor4f(light, light, light, 1.0f);
    constexpr float FAR = 1000.0f;
    static constexpr int SIDES[6][4][3] = {
        {{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},       {{-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}},
        {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},       {{-1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, -1, 1}},
        {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},       {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},
    };
    glBegin(GL_QUADS);
    for (const auto &side : SIDES) {
        for (const auto &corner : side) {
            glTexCoord3f(static_cast<float>(corner[0]), static_cast<float>(corner[1]), static_cast<float>(corner[2]));
            glVertex3f(FAR * static_cast<float>(corner[0]), FAR * static_cast<float>(corner[1]), FAR * static_cast<float>(corner[2]));
        }
    }
    glEnd();
    glDisable(GL_TEXTURE_CUBE_MAP);
    glColor4f(light, light, light, 1.0f);
    // The stars, each layer turning a little faster than the last.
    for (size_t layer = 0; layer < starLayers.size(); layer++) {
        glPopMatrix();
        glPushMatrix();
        TurnNebulaSky(cameraTurn, seconds, STAR_LAYERS[layer].drift);
        std::vector<StarVertex> &stars = starLayers[layer];
        for (StarVertex &star : stars)
            star.colour[3] = light;
        DrawStarLayer(stars, starTexture, STAR_LAYERS[layer].size);
    }
    glPopMatrix();
    glPushMatrix();
    TurnNebulaSky(cameraTurn, seconds, STAR_LAYERS[2].drift);
    for (StarVertex &star : brightStars)
        star.colour[3] = light;
    DrawStarLayer(brightStars, spikeTexture, 56.0f);
    glPopMatrix();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
}

}  // namespace scene
