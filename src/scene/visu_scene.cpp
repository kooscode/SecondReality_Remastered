// SPDX-License-Identifier: Unlicense
// SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

// The VISU scenes (visu_scene.hpp), in the formats the port's VISU code reads (third_party/second_reality_port,
// src/parts/visu/visu.cpp and u2a.cpp; the 1993 sources' VISU/CD.H). A scene NAME is:
//   NAME.00M    16 bytes of header, the palette (768 bytes of 6-bit red, green, blue) at 16, and at the 32-bit offset in
//               bytes 4 to 7 the object list: a 16-bit count n (the camera, object 0, included) and n - 1 16-bit file
//               numbers; an object whose number came before shares that file's shape.
//   NAME.001..  the objects: chunks of a 4-byte tag and a 32-bit length. VERT: a 16-bit count, 2 bytes, then per vertex
//               32-bit x, y, z, a 16-bit normal number and 2 bytes. NORM: a 16-bit count, a 16-bit count of the polygons'
//               own normals, then per normal 16-bit x, y, z (unit 16384) and 2 bytes. POLY: the polygons, each a byte of
//               sides, a byte of flags (2 two-sided, 12 the shading ramp's length, 16 smooth), a byte of colour (255 with
//               a fourth byte 255: not drawn), a byte, a 16-bit normal number and 16-bit vertex numbers. ORD0: two 16-bit
//               words, then 16-bit offsets into POLY of the polygons in drawing order, ending at 0. NAME: the name.
//   NAME.0AA    16-bit pairs naming the animation streams, the first number n of each being the stream's file
//               NAME.0XY with X = 'A' + n / 10 and Y = 'A' + n % 10.
// A stream is the scene's changes frame by frame: object records (an object number, whether it is shown, and which of
// its position and matrix entries change, by 8, 16 or 32-bit deltas), each frame ending with 255 and the field of view,
// the stream with 255, 255.

#include "scene/visu_scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <numbers>

#include "demo/data_files.hpp"

namespace scene {

namespace {

constexpr float UNIT = 16384.0f;  // the 1993 matrices' and normals' one

// --- Reading the files

// A little-endian 16-bit word at offset, or 0 past the end.
int16_t ReadWord(std::span<const uint8_t> bytes, size_t offset)
{
    if (offset + 2 > bytes.size())
        return 0;
    int16_t value;
    std::memcpy(&value, bytes.data() + offset, 2);
    return value;
}

int32_t ReadLong(std::span<const uint8_t> bytes, size_t offset)
{
    if (offset + 4 > bytes.size())
        return 0;
    int32_t value;
    std::memcpy(&value, bytes.data() + offset, 4);
    return value;
}

// Where an object file's chunks lie (offsets of their data in the file; 0 where missing).
struct ObjectChunks {
    size_t vertices = 0;
    size_t normals = 0;
    size_t polygons = 0;
    size_t order = 0;
    size_t name = 0;
};

ObjectChunks FindChunks(std::span<const uint8_t> file)
{
    ObjectChunks chunks;
    size_t offset = 0;
    while (offset + 8 <= file.size()) {
        const char *tag = reinterpret_cast<const char *>(file.data() + offset);
        size_t data = offset + 8;
        if (std::memcmp(tag, "END ", 4) == 0)
            break;
        if (std::memcmp(tag, "VERT", 4) == 0)
            chunks.vertices = data;
        else if (std::memcmp(tag, "NORM", 4) == 0)
            chunks.normals = data;
        else if (std::memcmp(tag, "POLY", 4) == 0)
            chunks.polygons = data;
        else if (std::memcmp(tag, "ORD0", 4) == 0 && chunks.order == 0)
            chunks.order = data;
        else if (std::memcmp(tag, "NAME", 4) == 0)
            chunks.name = data;
        int32_t length = ReadLong(file, offset + 4);
        if (length < 0)
            break;
        offset = data + static_cast<size_t>(length);
    }
    return chunks;
}

// --- Building the triangles

using xodk::math::Vector3;

constexpr int MAX_SIDES = 16;  // the 1993 polygon filler's limit
// How far each polygon lying on an earlier one of its object (a window on a wall) is lifted off it, in scene units, so
// the depth test keeps the 1993 drawing order between them.
constexpr float DECAL_LIFT = 5.0f;

struct Polygon {
    int sides;
    Vector3 points[MAX_SIDES];
    Vector3 normals[MAX_SIDES];
    Vector3 faceNormal;
    float planeDistance;
    Vector3 lowest;
    Vector3 highest;
};

Vector3 NormalAt(std::span<const uint8_t> file, const ObjectChunks &chunks, int index)
{
    int count = ReadWord(file, chunks.normals);
    if (index < 0 || index >= count)
        return Vector3{0.0f, 0.0f, 1.0f};
    size_t at = chunks.normals + 4 + static_cast<size_t>(index) * 8;
    Vector3 normal{static_cast<float>(ReadWord(file, at)), static_cast<float>(ReadWord(file, at + 2)), static_cast<float>(ReadWord(file, at + 4))};
    float length = xodk::math::Length(normal);
    if (length <= 0.0f)
        return Vector3{0.0f, 0.0f, 1.0f};
    return normal / length;
}

// The two coordinates of point across a plane whose normal is given: the axes other than the normal's largest.
void PlaneCoordinates(Vector3 point, Vector3 normal, float &u, float &v)
{
    float x = std::fabs(normal.x);
    float y = std::fabs(normal.y);
    float z = std::fabs(normal.z);
    if (z >= x && z >= y) {
        u = point.x;
        v = point.y;
    } else if (y >= x) {
        u = point.x;
        v = point.z;
    } else {
        u = point.y;
        v = point.z;
    }
}

// True when point (in polygon's plane) lies inside it: an even-odd count of its edges crossed on the way out.
bool Encloses(const Polygon &polygon, Vector3 point)
{
    float u = 0.0f;
    float v = 0.0f;
    PlaneCoordinates(point, polygon.faceNormal, u, v);
    bool inside = false;
    for (int side = 0; side < polygon.sides; side++) {
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 0.0f;
        float v1 = 0.0f;
        PlaneCoordinates(polygon.points[side], polygon.faceNormal, u0, v0);
        PlaneCoordinates(polygon.points[(side + 1) % polygon.sides], polygon.faceNormal, u1, v1);
        if ((v0 > v) != (v1 > v) && u < u0 + (u1 - u0) * (v - v0) / (v1 - v0))
            inside = !inside;
    }
    return inside;
}

Vector3 Middle(const Polygon &polygon)
{
    Vector3 sum{0.0f, 0.0f, 0.0f};
    for (int side = 0; side < polygon.sides; side++)
        sum = sum + polygon.points[side];
    return sum / static_cast<float>(polygon.sides);
}

// True when b lies in a's plane, the middle of one inside the other: b covers part of a (a window on a wall), rather
// than meeting it along an edge (the pieces of one roof).
bool LiesOn(const Polygon &a, const Polygon &b)
{
    if (xodk::math::Dot(a.faceNormal, b.faceNormal) < 0.999f)
        return false;
    if (std::fabs(a.planeDistance - b.planeDistance) > 2.0f)
        return false;
    return Encloses(a, Middle(b)) || Encloses(b, Middle(a));
}

void AddCorner(VisuShape &shape, Vector3 position, Vector3 normal, const VisuCorner &style)
{
    VisuCorner corner = style;
    corner.position[0] = position.x;
    corner.position[1] = position.y;
    corner.position[2] = position.z;
    corner.normal[0] = normal.x;
    corner.normal[1] = normal.y;
    corner.normal[2] = normal.z;
    shape.corners.push_back(corner);
}

// How far c turns left of the line from a to b, seen from the side normal faces: positive for a convex corner at b.
float Turn(Vector3 a, Vector3 b, Vector3 c, Vector3 normal)
{
    return xodk::math::Dot(xodk::math::Cross(b - a, c - b), normal);
}

// True when point lies inside triangle a, b, c (counter-clockwise about normal), or on its edges.
bool Inside(Vector3 point, Vector3 a, Vector3 b, Vector3 c, Vector3 normal)
{
    return Turn(a, b, point, normal) >= 0.0f && Turn(b, c, point, normal) >= 0.0f && Turn(c, a, point, normal) >= 0.0f;
}

// The polygon's triangles, by ear clipping (some 1993 polygons are concave: a fan would fold over their notches and
// leave holes), corners counter-clockwise (reversed and with normals turned round: the back face). Corners in a
// straight line make no triangle.
void AddTriangles(VisuShape &shape, const Polygon &polygon, const VisuCorner &style, bool back)
{
    int remaining[MAX_SIDES];
    int count = polygon.sides;
    for (int corner = 0; corner < count; corner++)
        remaining[corner] = corner;
    auto emit = [&](int first, int second, int third) {
        int order[3] = {first, back ? third : second, back ? second : third};
        for (int index : order) {
            Vector3 normal = back ? -polygon.normals[index] : polygon.normals[index];
            AddCorner(shape, polygon.points[index], normal, style);
        }
    };
    const Vector3 &normal = polygon.faceNormal;
    while (count > 3) {
        bool clipped = false;
        for (int at = 0; at < count && !clipped; at++) {
            int previous = remaining[(at + count - 1) % count];
            int current = remaining[at];
            int next = remaining[(at + 1) % count];
            const Vector3 &a = polygon.points[previous];
            const Vector3 &b = polygon.points[current];
            const Vector3 &c = polygon.points[next];
            float turn = Turn(a, b, c, normal);
            bool straight = std::fabs(turn) <= 1e-3f * xodk::math::Length(b - a) * xodk::math::Length(c - b);
            if (!straight) {
                if (turn < 0.0f)
                    continue;
                bool blocked = false;
                for (int other = 0; other < count && !blocked; other++) {
                    int index = remaining[other];
                    if (index == previous || index == current || index == next)
                        continue;
                    blocked = Inside(polygon.points[index], a, b, c, normal);
                }
                if (blocked)
                    continue;
                emit(previous, current, next);
            }
            for (int move = at; move + 1 < count; move++)
                remaining[move] = remaining[move + 1];
            count--;
            clipped = true;
        }
        // No ear (a polygon twisted out of its plane): the rest as a fan.
        if (!clipped) {
            for (int corner = 1; corner + 1 < count; corner++)
                emit(remaining[0], remaining[corner], remaining[corner + 1]);
            return;
        }
    }
    if (count == 3 && std::fabs(Turn(polygon.points[remaining[0]], polygon.points[remaining[1]], polygon.points[remaining[2]], normal)) > 0.0f)
        emit(remaining[0], remaining[1], remaining[2]);
}

// Reads one polygon record; false for one not drawn or damaged.
bool ReadPolygon(std::span<const uint8_t> file, const ObjectChunks &chunks, size_t record, Polygon &polygon, VisuCorner &style)
{
    if (record + 6 > file.size())
        return false;
    int sides = file[record];
    int flags = file[record + 1];
    if (file[record + 2] == 0xff && file[record + 3] == 0xff)
        return false;
    if (sides < 3 || sides > MAX_SIDES)
        return false;
    int vertexCount = ReadWord(file, chunks.vertices);
    polygon.sides = sides;
    polygon.faceNormal = NormalAt(file, chunks, ReadWord(file, record + 4));
    style.colour = file[record + 2];
    constexpr uint8_t RAMPS[4] = {1, 8, 16, 32};
    style.shades = RAMPS[(flags >> 2) & 3];
    style.smooth = (flags & 0x10) != 0;
    for (int side = 0; side < sides; side++) {
        int vertex = ReadWord(file, record + 6 + static_cast<size_t>(side) * 2);
        if (vertex < 0 || vertex >= vertexCount)
            return false;
        size_t at = chunks.vertices + 4 + static_cast<size_t>(vertex) * 16;
        polygon.points[side] =
            Vector3{static_cast<float>(ReadLong(file, at)), static_cast<float>(ReadLong(file, at + 4)), static_cast<float>(ReadLong(file, at + 8))};
        polygon.normals[side] = style.smooth ? NormalAt(file, chunks, ReadWord(file, at + 12)) : polygon.faceNormal;
    }
    // The corners' order by the face's normal (Newell's), turned when it faces the other way.
    Vector3 winding{0.0f, 0.0f, 0.0f};
    for (int side = 0; side < sides; side++) {
        Vector3 current = polygon.points[side];
        Vector3 next = polygon.points[(side + 1) % sides];
        winding.x += (current.y - next.y) * (current.z + next.z);
        winding.y += (current.z - next.z) * (current.x + next.x);
        winding.z += (current.x - next.x) * (current.y + next.y);
    }
    if (xodk::math::Dot(winding, polygon.faceNormal) < 0.0f) {
        std::reverse(polygon.points, polygon.points + sides);
        std::reverse(polygon.normals, polygon.normals + sides);
    }
    polygon.planeDistance = xodk::math::Dot(polygon.faceNormal, polygon.points[0]);
    polygon.lowest = polygon.points[0];
    polygon.highest = polygon.points[0];
    for (int side = 1; side < sides; side++) {
        Vector3 point = polygon.points[side];
        polygon.lowest = Vector3{std::min(polygon.lowest.x, point.x), std::min(polygon.lowest.y, point.y), std::min(polygon.lowest.z, point.z)};
        polygon.highest = Vector3{std::max(polygon.highest.x, point.x), std::max(polygon.highest.y, point.y), std::max(polygon.highest.z, point.z)};
    }
    return true;
}

bool LoadShape(const std::string &fileName, VisuShape &shape)
{
    const std::vector<uint8_t> &bytes = demo::LoadDataFile(fileName);
    std::span<const uint8_t> file(bytes);
    ObjectChunks chunks = FindChunks(file);
    if (chunks.vertices == 0 || chunks.normals == 0 || chunks.polygons == 0 || chunks.order == 0)
        return false;
    if (chunks.name != 0) {
        for (size_t at = chunks.name; at < file.size() && file[at] != 0; at++) {
            if (file[at] != '"')
                shape.name.push_back(static_cast<char>(file[at]));
        }
    }
    std::vector<Polygon> drawn;
    for (size_t entry = chunks.order + 4; entry + 2 <= file.size(); entry += 2) {
        auto offset = static_cast<uint16_t>(ReadWord(file, entry));
        if (offset == 0)
            break;
        Polygon polygon;
        VisuCorner style{};
        if (!ReadPolygon(file, chunks, chunks.polygons + offset, polygon, style))
            continue;
        int layer = 0;
        for (const Polygon &earlier : drawn) {
            if (LiesOn(earlier, polygon))
                layer++;
        }
        if (layer > 0) {
            Vector3 lift = polygon.faceNormal * (DECAL_LIFT * static_cast<float>(layer));
            for (int side = 0; side < polygon.sides; side++)
                polygon.points[side] = polygon.points[side] + lift;
        }
        style.polygon = static_cast<uint16_t>(drawn.size());
        style.layer = static_cast<uint8_t>(std::min(layer, 255));
        drawn.push_back(polygon);
        bool twoSided = (file[chunks.polygons + offset + 1] & 0x02) != 0;
        AddTriangles(shape, polygon, style, false);
        if (twoSided)
            AddTriangles(shape, polygon, style, true);
    }
    return true;
}

}  // namespace

// --- The scene

bool LoadVisuScene(std::string_view name, VisuScene &scene)
{
    std::string base(name);
    const std::vector<uint8_t> &main = demo::LoadDataFile(base + ".00M");
    std::span<const uint8_t> file(main);
    if (file.size() < 16 + 768)
        return false;
    std::memcpy(scene.palette, file.data() + 16, 768);
    auto list = static_cast<size_t>(ReadLong(file, 4));
    int count = ReadWord(file, list);
    if (count < 1 || list + static_cast<size_t>(count) * 2 > file.size())
        return false;
    scene.shapes.clear();
    scene.shapeOfObject.assign(static_cast<size_t>(count), -1);
    std::map<int, int> shapeOfFile;
    for (int object = 1; object < count; object++) {
        int number = ReadWord(file, list + 2 * static_cast<size_t>(object));
        auto found = shapeOfFile.find(number);
        if (found == shapeOfFile.end()) {
            char fileName[32];
            std::snprintf(fileName, sizeof(fileName), "%s.%03d", base.c_str(), number);
            VisuShape shape;
            if (!LoadShape(fileName, shape))
                return false;
            scene.shapes.push_back(std::move(shape));
            found = shapeOfFile.emplace(number, static_cast<int>(scene.shapes.size()) - 1).first;
        }
        scene.shapeOfObject[static_cast<size_t>(object)] = found->second;
    }
    const std::vector<uint8_t> &streams = demo::LoadDataFile(base + ".0AA");
    int first = ReadWord(streams, 0);
    if (first <= 0)
        return false;
    std::string streamName = base + ".0";
    streamName.push_back(static_cast<char>('A' + first / 10));
    streamName.push_back(static_cast<char>('A' + first % 10));
    scene.animation = demo::LoadDataFile(streamName);
    return !scene.animation.empty();
}

Vector3 PaletteColour(const VisuScene &scene, int index)
{
    const uint8_t *entry = &scene.palette[std::clamp(index, 0, 255) * 3];
    return Vector3{entry[0] / 63.0f, entry[1] / 63.0f, entry[2] / 63.0f};
}

// --- The animation

void VisuAnimation::Start(const VisuScene &scene)
{
    poses.assign(scene.shapeOfObject.size(), VisuPose{});
    stream = &scene.animation;
    readPosition = 0;
    frame = 0;
    fieldOfView = 0;
    ended = false;
}

int32_t VisuAnimation::ReadDelta(unsigned size)
{
    std::span<const uint8_t> bytes(*stream);
    int32_t value = 0;
    switch (size & 3) {
    case 1:
        value = static_cast<int8_t>(readPosition < bytes.size() ? bytes[readPosition] : 0);
        readPosition += 1;
        break;
    case 2:
        value = ReadWord(bytes, readPosition);
        readPosition += 2;
        break;
    case 3:
        value = ReadLong(bytes, readPosition);
        readPosition += 4;
        break;
    default:
        break;
    }
    return value;
}

bool VisuAnimation::Step()
{
    std::span<const uint8_t> bytes(*stream);
    if (ended)
        return false;
    int object = 0;
    for (;;) {
        if (readPosition + 1 >= bytes.size()) {
            ended = true;
            return false;
        }
        unsigned code = bytes[readPosition++];
        if (code == 0xff) {
            code = bytes[readPosition++];
            if (code <= 0x7f) {
                fieldOfView = static_cast<int>(code);
                frame++;
                return true;
            }
            if (code == 0xff) {
                ended = true;
                return false;
            }
        }
        if ((code & 0xc0) == 0xc0) {
            object = static_cast<int>((code & 0x3f) << 4);
            code = readPosition < bytes.size() ? bytes[readPosition++] : 0;
        }
        object = (object & 0xff0) | static_cast<int>(code & 0xf);
        if (object >= static_cast<int>(poses.size())) {
            ended = true;
            return false;
        }
        VisuPose &pose = poses[static_cast<size_t>(object)];
        if ((code & 0xc0) == 0x80)
            pose.visible = true;
        else if ((code & 0xc0) == 0x40)
            pose.visible = false;
        // Which entries change: 2 bits of delta size for x, y and z, a bit for 16-bit matrix deltas (else 8), and a
        // bit per matrix entry.
        unsigned changes = 0;
        unsigned changeBytes = (code >> 4) & 3;
        for (unsigned index = 0; index < changeBytes && readPosition < bytes.size(); index++)
            changes |= static_cast<unsigned>(bytes[readPosition++]) << (8 * index);
        for (int axis = 0; axis < 3; axis++) {
            auto delta = static_cast<uint32_t>(ReadDelta(changes >> (2 * axis)));
            pose.position[axis] = static_cast<int32_t>(static_cast<uint32_t>(pose.position[axis]) + delta);
        }
        unsigned matrixSize = (changes & 0x40) != 0 ? 2 : 1;
        for (int entry = 0; entry < 9; entry++) {
            if ((changes & (0x80u << entry)) != 0) {
                auto delta = static_cast<uint32_t>(ReadDelta(matrixSize));
                pose.matrix[entry] = static_cast<int32_t>(static_cast<uint32_t>(pose.matrix[entry]) + delta);
            }
        }
    }
}

// --- Playback

namespace {

// A camera moving more than this between two 1993 frames has cut to another shot.
constexpr float CUT_DISTANCE = 6000.0f;

xodk::math::Matrix4 BlendedMatrix(const VisuPose &from, const VisuPose &to, float share)
{
    float matrix[9];
    float position[3];
    for (int entry = 0; entry < 9; entry++) {
        auto first = static_cast<float>(from.matrix[entry]);
        matrix[entry] = (first + (static_cast<float>(to.matrix[entry]) - first) * share) / UNIT;
    }
    for (int axis = 0; axis < 3; axis++) {
        auto first = static_cast<float>(from.position[axis]);
        position[axis] = first + (static_cast<float>(to.position[axis]) - first) * share;
    }
    // Row times column in 1993: the rows are the GL matrix's rows, its columns the 1993 matrix's columns.
    xodk::math::Matrix4 result;
    result.columns[0] = xodk::math::Vector4{matrix[0], matrix[3], matrix[6], 0.0f};
    result.columns[1] = xodk::math::Vector4{matrix[1], matrix[4], matrix[7], 0.0f};
    result.columns[2] = xodk::math::Vector4{matrix[2], matrix[5], matrix[8], 0.0f};
    result.columns[3] = xodk::math::Vector4{position[0], position[1], position[2], 1.0f};
    return result;
}

}  // namespace

xodk::math::Matrix4 PoseTransform(const VisuPose &pose)
{
    return BlendedMatrix(pose, pose, 0.0f);
}

void VisuPlayback::Start(const VisuScene &scene)
{
    animation.Start(scene);
    animation.Step();
    previous = animation.poses;
    share = 0.0;
    cut = false;
    ended = false;
}

void VisuPlayback::SeekTo(double frame)
{
    double wanted = std::max(frame, 1.0);
    auto whole = static_cast<int>(std::floor(wanted));
    while (!ended && animation.frame < whole + 1) {
        std::vector<VisuPose> before = animation.poses;
        if (!animation.Step()) {
            ended = true;
            break;
        }
        previous = std::move(before);
    }
    share = ended ? 1.0 : wanted - whole;
    if (animation.frame > whole + 1)
        share = 0.0;
    const VisuPose &from = previous[0];
    const VisuPose &to = animation.poses[0];
    float moved = 0.0f;
    for (int axis = 0; axis < 3; axis++) {
        float step = static_cast<float>(to.position[axis]) - static_cast<float>(from.position[axis]);
        moved += step * step;
    }
    cut = std::sqrt(moved) > CUT_DISTANCE;
}

xodk::math::Matrix4 VisuPlayback::Transform(int object) const
{
    const VisuPose &from = previous[static_cast<size_t>(object)];
    const VisuPose &to = animation.poses[static_cast<size_t>(object)];
    auto amount = static_cast<float>(share);
    if (cut || !from.visible || !to.visible)
        amount = share < 0.5 ? 0.0f : 1.0f;
    if (object == 0)
        amount = cut ? (share < 0.5 ? 0.0f : 1.0f) : static_cast<float>(share);
    xodk::math::Matrix4 transform = BlendedMatrix(from, to, amount);
    if (object != 0)
        return transform;
    // The 1993 camera space (x right, y down, z ahead) into GL's eye space (x right, y up, z behind).
    xodk::math::Matrix4 turn = xodk::math::MakeScaling(Vector3{1.0f, -1.0f, -1.0f});
    return xodk::math::Multiply(turn, transform);
}

bool VisuPlayback::Visible(int object) const
{
    const VisuPose &pose = share < 0.5 ? previous[static_cast<size_t>(object)] : animation.poses[static_cast<size_t>(object)];
    return pose.visible;
}

float VisuPlayback::HorizontalTangent() const
{
    int angle = std::clamp(animation.fieldOfView * 2, 8, 255);
    return std::tan(static_cast<float>(angle) * std::numbers::pi_v<float> / 512.0f);
}

int VisuPlayback::ObjectCount() const
{
    return static_cast<int>(animation.poses.size());
}

// --- Smoothed motion

namespace {

constexpr int SMOOTHING_REACH = 6;       // frames each way averaged
constexpr float SMOOTHING_SPREAD = 2.0f;  // the Gaussian's standard deviation, in frames

// Catmull-Rom through four points, at share (0 to 1) between the middle two.
Vector3 CurveThrough(Vector3 before, Vector3 from, Vector3 to, Vector3 after, float share)
{
    float square = share * share;
    float cube = square * share;
    return (from * 2.0f + (to - before) * share + (before * 2.0f - from * 5.0f + to * 4.0f - after) * square +
            (from * 3.0f - before - to * 3.0f + after) * cube) *
           0.5f;
}

}  // namespace

void SmoothedMotion::Build(const VisuScene &scene, std::span<const int> kept)
{
    objects.assign(kept.begin(), kept.end());
    std::vector<std::vector<Key>> raw(objects.size());
    VisuAnimation animation;
    animation.Start(scene);
    while (animation.Step()) {
        for (size_t index = 0; index < objects.size(); index++) {
            const VisuPose &pose = animation.poses[static_cast<size_t>(objects[index])];
            xodk::math::Matrix4 matrix = PoseTransform(pose);
            Key key;
            for (int axis = 0; axis < 3; axis++) {
                const xodk::math::Vector4 &column = matrix.columns[axis];
                key.axes[axis] = Vector3{column.x, column.y, column.z};
            }
            key.position = Vector3{matrix.columns[3].x, matrix.columns[3].y, matrix.columns[3].z};
            if (objects[index] == 0) {
                // The camera: its axes in the world are the pose's rows, its place minus them times the pose's position.
                Vector3 rows[3] = {{key.axes[0].x, key.axes[1].x, key.axes[2].x},
                                   {key.axes[0].y, key.axes[1].y, key.axes[2].y},
                                   {key.axes[0].z, key.axes[1].z, key.axes[2].z}};
                Vector3 place = -(rows[0] * key.position.x + rows[1] * key.position.y + rows[2] * key.position.z);
                for (int axis = 0; axis < 3; axis++)
                    key.axes[axis] = rows[axis];
                key.position = place;
            }
            key.shown = pose.visible || objects[index] == 0;
            const std::vector<Key> &path = raw[index];
            key.cut = !path.empty() && xodk::math::Length(key.position - path.back().position) > CUT_DISTANCE;
            raw[index].push_back(key);
        }
    }
    paths.assign(objects.size(), {});
    for (size_t index = 0; index < objects.size(); index++) {
        const std::vector<Key> &path = raw[index];
        std::vector<Key> &smoothed = paths[index];
        smoothed = path;
        auto count = static_cast<int>(path.size());
        for (int frame = 0; frame < count; frame++) {
            if (!path[static_cast<size_t>(frame)].shown)
                continue;
            Vector3 axes[3] = {};
            Vector3 position{0.0f, 0.0f, 0.0f};
            float total = 0.0f;
            // Outward each way from the frame, up to a cut or a hidden frame.
            for (int direction : {-1, 1}) {
                for (int offset = direction == -1 ? 0 : 1; offset <= SMOOTHING_REACH; offset++) {
                    int other = frame + direction * offset;
                    if (other < 0 || other >= count)
                        break;
                    // A cut between other and its neighbour toward frame ends the reach.
                    int later = direction == -1 ? other + 1 : other;
                    if (offset > 0 && path[static_cast<size_t>(later)].cut)
                        break;
                    const Key &neighbour = path[static_cast<size_t>(other)];
                    if (!neighbour.shown)
                        break;
                    float weight = std::exp(-static_cast<float>(offset * offset) / (2.0f * SMOOTHING_SPREAD * SMOOTHING_SPREAD));
                    for (int axis = 0; axis < 3; axis++)
                        axes[axis] = axes[axis] + neighbour.axes[axis] * weight;
                    position = position + neighbour.position * weight;
                    total += weight;
                }
            }
            Key &key = smoothed[static_cast<size_t>(frame)];
            for (int axis = 0; axis < 3; axis++)
                key.axes[axis] = axes[axis] / total;
            key.position = position / total;
        }
    }
}

bool SmoothedMotion::Has(int object) const
{
    return std::find(objects.begin(), objects.end(), object) != objects.end();
}

xodk::math::Matrix4 SmoothedMotion::Transform(int object, double frame) const
{
    auto found = std::find(objects.begin(), objects.end(), object);
    const std::vector<Key> &path = paths[static_cast<size_t>(found - objects.begin())];
    if (path.empty())
        return xodk::math::MakeIdentity();
    auto last = static_cast<int>(path.size()) - 1;
    // The poses after whole steps: path[0] is frame 1.
    double wanted = std::clamp(frame - 1.0, 0.0, static_cast<double>(std::max(last, 0)));
    int from = std::min(static_cast<int>(std::floor(wanted)), std::max(last - 1, 0));
    int to = std::min(from + 1, last);
    auto share = static_cast<float>(wanted - from);
    auto usable = [&](int index, int beside) {
        // A neighbouring pose the curve may use: shown, and no cut between it and beside.
        if (index < 0 || index > last || !path[static_cast<size_t>(index)].shown)
            return false;
        int later = std::max(index, beside);
        return !path[static_cast<size_t>(later)].cut;
    };
    Key key;
    if (!usable(to, from) || !path[static_cast<size_t>(from)].shown) {
        key = path[static_cast<size_t>(share < 0.5f ? from : to)];
    } else {
        const Key &start = path[static_cast<size_t>(from)];
        const Key &end = path[static_cast<size_t>(to)];
        const Key &before = usable(from - 1, from) ? path[static_cast<size_t>(from - 1)] : start;
        const Key &after = usable(to + 1, to) ? path[static_cast<size_t>(to + 1)] : end;
        for (int axis = 0; axis < 3; axis++)
            key.axes[axis] = CurveThrough(before.axes[axis], start.axes[axis], end.axes[axis], after.axes[axis], share);
        key.position = CurveThrough(before.position, start.position, end.position, after.position, share);
    }
    // Square the axes again (averaging leaves them a little off), keeping each one's length and side.
    Vector3 lengths{xodk::math::Length(key.axes[0]), xodk::math::Length(key.axes[1]), xodk::math::Length(key.axes[2])};
    Vector3 first = xodk::math::Normalize(key.axes[0]);
    Vector3 second = xodk::math::Normalize(key.axes[1] - first * xodk::math::Dot(first, key.axes[1]));
    Vector3 third = key.axes[2] - first * xodk::math::Dot(first, key.axes[2]) - second * xodk::math::Dot(second, key.axes[2]);
    third = xodk::math::Normalize(third);
    key.axes[0] = first * lengths.x;
    key.axes[1] = second * lengths.y;
    key.axes[2] = third * lengths.z;
    xodk::math::Matrix4 result;
    if (object != 0) {
        for (int axis = 0; axis < 3; axis++)
            result.columns[axis] = xodk::math::Vector4{key.axes[axis].x, key.axes[axis].y, key.axes[axis].z, 0.0f};
        result.columns[3] = xodk::math::Vector4{key.position.x, key.position.y, key.position.z, 1.0f};
        return result;
    }
    // The camera's pose again: its axes in the world as the rows, its position minus them times its place.
    const Vector3 &right = key.axes[0];
    const Vector3 &down = key.axes[1];
    const Vector3 &ahead = key.axes[2];
    result.columns[0] = xodk::math::Vector4{right.x, down.x, ahead.x, 0.0f};
    result.columns[1] = xodk::math::Vector4{right.y, down.y, ahead.y, 0.0f};
    result.columns[2] = xodk::math::Vector4{right.z, down.z, ahead.z, 0.0f};
    result.columns[3] = xodk::math::Vector4{-xodk::math::Dot(right, key.position), -xodk::math::Dot(down, key.position),
                                            -xodk::math::Dot(ahead, key.position), 1.0f};
    // The 1993 camera space (x right, y down, z ahead) into GL's eye space (x right, y up, z behind).
    return xodk::math::Multiply(xodk::math::MakeScaling(Vector3{1.0f, -1.0f, -1.0f}), result);
}

}  // namespace scene
