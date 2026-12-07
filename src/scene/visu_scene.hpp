// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The 1993 vector parts' scenes (visu_scene.cpp): PSI's VISU engine files that U2A and U2E were drawn from, read into
// triangles for buffer objects, and their animation played back frame by frame as the 1993 parts stepped it, so the
// remastered parts fly the same camera paths and objects.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <xodk.hpp>

namespace scene {

// --- The scene

// A corner of a triangle of a 1993 object, in the object's own coordinates (the scenes' units: a city block is 5000).
struct VisuCorner {
    float position[3];
    float normal[3];        // unit length: the polygon's own, or the vertex's for smooth-shaded polygons
    uint8_t colour;         // the palette entry the polygon's shading ramp starts at
    uint8_t shades;         // the ramp's length: 1, 8, 16 or 32 entries, dark to light
    bool smooth;            // shaded across the polygon (Gouraud) in 1993, flat otherwise
    uint8_t layer;          // 0, or how many earlier polygons of its object it lies on (a window on a wall: 1)
    uint16_t polygon;       // the polygon's number in its object, in the 1993 drawing order
};

// One of the scene's object files: its triangles, counter-clockwise seen from the side its normal faces (two-sided
// polygons have a triangle facing each way).
struct VisuShape {
    std::string name;  // as 1993 named it ("Sippi", "_platform"); a name starting with _ was ground, drawn first
    std::vector<VisuCorner> corners;
};

struct VisuScene {
    uint8_t palette[768];        // 256 colours, red, green and blue from 0 to 63
    std::vector<VisuShape> shapes;
    std::vector<int> shapeOfObject;  // per object number: its shape, -1 for object 0, the camera
    std::vector<uint8_t> animation;  // the first animation stream, the one the 1993 parts played
};

// Reads the scene NAME (U2A, U2E) from the 1993 data; false when a file is missing or damaged.
[[nodiscard]] bool LoadVisuScene(std::string_view name, VisuScene &scene);

// The palette entry index as a colour from 0 to 1.
[[nodiscard]] xodk::math::Vector3 PaletteColour(const VisuScene &scene, int index);

// --- The animation

// Where an object is, as the 1993 stream keeps it: a 3 x 3 matrix in units of 16384, applied as row times column, and
// a position. For object 0 they take the world into the camera's space (x right, y down, z ahead).
struct VisuPose {
    int32_t matrix[9];
    int32_t position[3];
    bool visible;
};

// The pose as a GL matrix: object to world (or, for object 0, world to the 1993 camera space).
[[nodiscard]] xodk::math::Matrix4 PoseTransform(const VisuPose &pose);

// The stream played one 1993 frame at a time: Step parses the next frame's changes.
class VisuAnimation {
public:
    void Start(const VisuScene &scene);
    // False once the stream has ended (the pose stays at its last frame).
    bool Step();

    std::vector<VisuPose> poses;  // per object number
    int frame = 0;                // frames stepped since Start
    int fieldOfView = 0;          // the stream's field of view byte: the horizontal half angle in 256ths of 180 degrees

private:
    const std::vector<uint8_t> *stream = nullptr;
    size_t readPosition = 0;
    bool ended = false;

    [[nodiscard]] int32_t ReadDelta(unsigned size);
};

// The animation between two 1993 frames: the poses of frames n and n + 1, blended for a frame drawn between them.
class VisuPlayback {
public:
    void Start(const VisuScene &scene);
    // Steps the stream so that frame (fractional, from 0) lies between the two poses kept.
    void SeekTo(double frame);

    // Object number's transform at the frame sought: for object 0 the world to the GL eye (x right, y up, looking
    // down -z), for the others the object to the world.
    [[nodiscard]] xodk::math::Matrix4 Transform(int object) const;
    [[nodiscard]] bool Visible(int object) const;
    // The tangent of the horizontal half angle of view.
    [[nodiscard]] float HorizontalTangent() const;
    [[nodiscard]] int ObjectCount() const;

private:
    VisuAnimation animation;
    std::vector<VisuPose> previous;  // frame animation.frame - 1
    double share = 0.0;              // between previous (0) and animation.poses (1)
    bool cut = false;                // the camera jumped between the two: no blending
    bool ended = false;
};

// --- Smoothed motion

// The paths of some of the scene's objects (the camera, object 0, among them) through the whole stream, smoothed. The
// 1993 poses are whole numbers, rounded frame by frame, and stepped 35 or 70 times a second: played as they are, the
// camera shakes a pixel or two at every step and its speed jumps at each. Here each pose is a Gaussian average of its
// neighbours' (never across a cut, only over frames the object is shown in), and the frames between follow a
// Catmull-Rom curve through them, so place, speed and turning all change smoothly.
class SmoothedMotion {
public:
    // Plays the scene's stream once and keeps the objects' paths.
    void Build(const VisuScene &scene, std::span<const int> objects);
    [[nodiscard]] bool Has(int object) const;
    // The object's transform at frame (as VisuPlayback::SeekTo counts frames), as VisuPlayback::Transform gives it.
    [[nodiscard]] xodk::math::Matrix4 Transform(int object, double frame) const;

private:
    // A pose: for objects their axes (the transform's columns) and position in the world, for the camera its axes and
    // place in the world (the inverse of its pose).
    struct Key {
        xodk::math::Vector3 axes[3];
        xodk::math::Vector3 position;
        bool shown;
        bool cut;  // the object jumped here from the frame before
    };

    std::vector<int> objects;
    std::vector<std::vector<Key>> paths;  // per object kept, per frame (from 1, as the poses after that many steps)
};

}  // namespace scene
