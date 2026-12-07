# SPDX-License-Identifier: Unlicense
# SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

# RAYSCRL's sword made ready for the console at build time (the Makefile's part_pictures): SWORD.RGBA, its white
# background keyed out to alpha, turned to lie flat with its point on the left, cropped to it and fitted into
# 1024 x 256 texels (RGBA, row after row from the top); and the solid the picture is laid on, SWORD.MESH, with its
# normals per texel, SWORD_NORMALS.RGBA.
#
# The solid: the picture's outline given depth by part (model_depths): a thin blade, bevelled to sharp edges from a
# ridge down its middle; the vines round over it; a thicker guard with rounded gems; a round grip and pommel. A grid
# over the picture, a cell for every cell the outline touches, makes its front, raised to those depths, and its back,
# the front mirrored, both meeting at the outline. Coordinates: x along the sword from its point (0) to its pommel
# (1), y up the picture, z out of its front, in lengths of the sword; the picture is drawn SWORD_BREADTH times its
# height, as the part shows it.
#
# SWORD.MESH (little-endian): the vertex count, the front's index count and the back's (uint32 each); the vertices
# (position x, y, z, normal x, y, z, picture u, v: float32 each); the front's indices, then the back's (uint16 each).
# SWORD_NORMALS.RGBA: 512 x 128 texels, RGB the front's normal (0 to 255 for -1 to 1, in the coordinates above) from
# the depths and the picture's fine relief, alpha how much the surface shines like metal.
#
# Usage: closing_art.py ART_FOLDER DATA_FOLDER. Needs Pillow.

import math
import os
import struct
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

SWORD_SIZE = (1024, 256)


def find(folder, prefix):
    for name in sorted(os.listdir(folder)):
        if name.startswith(prefix):
            return os.path.join(folder, name)
    sys.exit(f"closing_art: no {prefix}* picture in {folder}")


# The background: the near-white pixels joined to the picture's corners (a flood fill), with a soft edge; edge pixels
# have the white they were blended with taken out again, so no white fringe shows over the dark water.
def key_white(picture):
    rgb = picture.convert("RGB")
    marked = rgb.copy()
    for corner in ((0, 0), (rgb.width - 1, 0), (0, rgb.height - 1), (rgb.width - 1, rgb.height - 1)):
        ImageDraw.floodfill(marked, corner, (255, 0, 255), thresh=40)
    background = ImageChops.difference(marked, Image.new("RGB", rgb.size, (255, 0, 255))).convert("L")
    alpha = background.point(lambda value: 0 if value == 0 else 255).filter(ImageFilter.GaussianBlur(1.2))
    alpha = ImageChops.multiply(alpha, background.point(lambda value: 0 if value == 0 else 255))
    pixels = []
    for (red, green, blue), a in zip(rgb.getdata(), alpha.getdata()):
        if a == 0:
            pixels.append((0, 0, 0, 0))
            continue
        share = 255 - a
        pixels.append(tuple(max(0, min(255, (c * 255 - share * 255) // a)) for c in (red, green, blue)) + (a,))
    keyed = Image.new("RGBA", rgb.size)
    keyed.putdata(pixels)
    return keyed


# The angle (degrees, counter-clockwise) that lays the shape of mask level: its principal axis, from its moments.
def level_angle(mask):
    small = mask.resize((mask.width // 4, mask.height // 4))
    points = [(index % small.width, index // small.width) for index, value in enumerate(small.getdata()) if value > 128]
    count = len(points)
    mean_x = sum(x for x, _ in points) / count
    mean_y = sum(y for _, y in points) / count
    across = sum((x - mean_x) ** 2 for x, _ in points)
    down = sum((y - mean_y) ** 2 for _, y in points)
    both = sum((x - mean_x) * (y - mean_y) for x, y in points)
    return math.degrees(0.5 * math.atan2(2 * both, across - down))


# The white seen through the vines' loops is not joined to the corners: near-white pixels beside the blade are
# background too (the blade, a band along the middle up to the guard, keeps its own highlights).
def clear_loops(sword):
    pixels = sword.load()
    for y in range(sword.height):
        on_blade = 0.37 * sword.height < y < 0.63 * sword.height
        for x in range(sword.width):
            red, green, blue, alpha = pixels[x, y]
            if alpha == 0 or (on_blade and x < 0.73 * sword.width):
                continue
            darkest = min(red, green, blue)
            if darkest > 236:
                pixels[x, y] = (red, green, blue, 0)
            elif darkest > 212:
                pixels[x, y] = (red, green, blue, alpha * (236 - darkest) // 24)


def make_sword(path, target):
    keyed = key_white(Image.open(path))
    box = keyed.getchannel("A").point(lambda value: 255 if value > 24 else 0).getbbox()
    shape = keyed.crop(box)
    level = shape.rotate(level_angle(shape.getchannel("A")), resample=Image.BICUBIC, expand=True)
    level = level.crop(level.getchannel("A").point(lambda value: 255 if value > 24 else 0).getbbox())
    scale = min(SWORD_SIZE[0] / level.width, SWORD_SIZE[1] / level.height)
    fitted = level.resize((max(1, round(level.width * scale)), max(1, round(level.height * scale))), Image.LANCZOS)
    canvas = Image.new("RGBA", SWORD_SIZE, (0, 0, 0, 0))
    canvas.paste(fitted, ((SWORD_SIZE[0] - fitted.width) // 2, (SWORD_SIZE[1] - fitted.height) // 2))
    clear_loops(canvas)
    with open(target, "wb") as file:
        file.write(canvas.tobytes())
    return canvas


MODEL_SIZE = (512, 128)  # the depths' and normals' texels
MODEL_CELL = 4           # texels a grid cell of the solid
SWORD_BREADTH = 1.9
GUARD_START = 0.705      # where the parts begin along the sword, 0 its point, 1 its pommel's end
GRIP_START = 0.775
POMMEL_START = 0.94


# The distance (in texels) from each texel of mask (a list of rows of booleans) to the nearest texel outside it, by two
# chamfer passes.
def inside_distance(mask):
    height, width = len(mask), len(mask[0])
    big = 1e9
    distance = [[big if mask[y][x] else 0.0 for x in range(width)] for y in range(height)]
    steps = ((-1, 0, 1.0), (0, -1, 1.0), (-1, -1, 1.414), (1, -1, 1.414))
    for y in range(height):
        row = distance[y]
        for x in range(width):
            if row[x] == 0.0:
                continue
            best = row[x]
            for dx, dy, cost in steps:
                nx, ny = x + dx, y + dy
                value = distance[ny][nx] + cost if 0 <= nx < width and 0 <= ny < height else cost
                best = min(best, value)
            row[x] = best
    for y in range(height - 1, -1, -1):
        row = distance[y]
        for x in range(width - 1, -1, -1):
            if row[x] == 0.0:
                continue
            best = row[x]
            for dx, dy, cost in steps:
                nx, ny = x - dx, y - dy
                value = distance[ny][nx] + cost if 0 <= nx < width and 0 <= ny < height else cost
                best = min(best, value)
            row[x] = best
    return distance


# A round section of half width radius at distance from its edge.
def round_depth(distance, radius):
    distance = min(distance, radius)
    return math.sqrt(max(distance * (2 * radius - distance), 0.0))


# The solid's half depth at each texel (in texels across), the picture's fine relief added for the normals, and how
# metal each texel is.
def model_depths(picture):
    width, height = MODEL_SIZE
    small = picture.resize(MODEL_SIZE, Image.LANCZOS)
    pixels = small.load()
    alpha = [[pixels[x, y][3] for x in range(width)] for y in range(height)]
    shape = [[alpha[y][x] > 100 for x in range(width)] for y in range(height)]
    saturation = [[0.0] * width for _ in range(height)]
    lightness = [[0.0] * width for _ in range(height)]
    for y in range(height):
        for x in range(width):
            red, green, blue, _ = pixels[x, y]
            top, bottom = max(red, green, blue), min(red, green, blue)
            saturation[y][x] = (top - bottom) / top if top > 0 else 0.0
            lightness[y][x] = (red + green + blue) / 765.0
    steel = [[shape[y][x] and saturation[y][x] < 0.2 for x in range(width)] for y in range(height)]
    vine = [[shape[y][x] and not steel[y][x] for x in range(width)] for y in range(height)]
    everything = inside_distance(shape)
    vines = inside_distance(vine)
    # The blade's edges, column by column: the steel's extent in the band the blade lies in, smoothed along it.
    middle = height // 2
    tops, bottoms = [], []
    for x in range(width):
        rows = [y for y in range(middle - 24, middle + 24) if steel[y][x]]
        tops.append(min(rows) if rows else middle)
        bottoms.append(max(rows) if rows else middle)
    blade_end = int(GUARD_START * width)

    # A median against the vines' gaps, then an average, so the bevels run straight.
    def median(values, x):
        near = sorted(values[max(0, x - 6):x + 7])
        return near[len(near) // 2]

    tops = [median(tops, x) for x in range(width)]
    bottoms = [median(bottoms, x) for x in range(width)]

    def smooth(values, x):
        near = values[max(0, x - 8):x + 9]
        return sum(near) / len(near)

    depth = [[0.0] * width for _ in range(height)]
    metal = [[0.0] * width for _ in range(height)]
    for y in range(height):
        for x in range(width):
            if not shape[y][x]:
                continue
            along = x / width
            if along < GUARD_START:
                top, bottom = smooth(tops, x), smooth(bottoms, min(x, blade_end))
                to_edge = min(y - top, bottom - y)
                blade = 4.0 * min(to_edge / 8.0, 1.0) if to_edge > 0 else 0.0
                rounded = round_depth(vines[y][x], 2.5) if vine[y][x] else 0.0
                value = blade + rounded
            elif along < GRIP_START:
                value = round_depth(everything[y][x], 9.0 if steel[y][x] else 11.0)
            elif along < POMMEL_START:
                value = round_depth(everything[y][x], 13.0)
            else:
                value = round_depth(everything[y][x], 16.0)
            depth[y][x] = value
            metal[y][x] = 0.8 if steel[y][x] and lightness[y][x] > 0.25 else (0.5 if along >= GUARD_START and along < GRIP_START else 0.1)
    # The fine relief: the picture's light and dark, less its blur, as small heights.
    blurred = small.convert("L").filter(ImageFilter.GaussianBlur(2.0)).load()
    relief = [[depth[y][x] + (1.6 * (lightness[y][x] - blurred[x, y] / 255.0) if shape[y][x] else 0.0) for x in range(width)] for y in range(height)]
    return depth, relief, metal


# Texel sizes in the solid's coordinates: across (x) and up (y).
def texel_sizes():
    width, height = MODEL_SIZE
    return 1.0 / width, 0.25 * SWORD_BREADTH / height


# The normal of heights (texels across) at x, y: z out of the front.
def normal_at(heights, x, y):
    width, height = MODEL_SIZE
    across, up = texel_sizes()
    depth_unit = 1.0 / width

    def at(px, py):
        return heights[min(max(py, 0), height - 1)][min(max(px, 0), width - 1)] * depth_unit

    slope_x = (at(x + 1, y) - at(x - 1, y)) / (2 * across)
    slope_y = (at(x, y - 1) - at(x, y + 1)) / (2 * up)  # rows run down the picture, y up it
    length = math.sqrt(slope_x * slope_x + slope_y * slope_y + 1.0)
    return (-slope_x / length, -slope_y / length, 1.0 / length)


def make_sword_model(picture, mesh_target, normals_target):
    width, height = MODEL_SIZE
    depth, relief, metal = model_depths(picture)
    texels = bytearray()
    for y in range(height):
        for x in range(width):
            normal = normal_at(relief, x, y)
            texels += bytes(max(0, min(255, round(127.5 + 127.5 * value))) for value in normal)
            texels.append(round(255 * metal[y][x]))
    with open(normals_target, "wb") as file:
        file.write(texels)
    # The grid: a cell wherever the picture is not clear; the points on the outline of the cells kept flat.
    alpha = picture.resize(MODEL_SIZE, Image.BOX).getchannel("A").load()
    columns, rows = width // MODEL_CELL, height // MODEL_CELL
    filled = [[any(alpha[cx * MODEL_CELL + dx, cy * MODEL_CELL + dy] > 30 for dx in range(MODEL_CELL) for dy in range(MODEL_CELL))
               for cx in range(columns)] for cy in range(rows)]

    def touches(cx, cy):
        return [filled[y][x] for x in (cx - 1, cx) for y in (cy - 1, cy) if 0 <= x < columns and 0 <= y < rows]

    across, up = texel_sizes()
    vertices, numbers = [], {}
    for py in range(rows + 1):
        for px in range(columns + 1):
            cells = touches(px, py)
            if not any(cells):
                continue
            x, y = min(px * MODEL_CELL, width - 1), min(py * MODEL_CELL, height - 1)
            inner = all(cells) and len(cells) == 4
            z = depth[y][x] / width if inner else 0.0
            normal = normal_at(depth, x, y) if inner else (0.0, 0.0, 1.0)
            numbers[(px, py)] = len(vertices)
            vertices.append((px * MODEL_CELL * across, (height / 2 - py * MODEL_CELL) * up, z, normal, px / columns, py / rows))
    count = len(vertices)
    front, back = [], []
    for cy in range(rows):
        for cx in range(columns):
            if not filled[cy][cx]:
                continue
            a, b = numbers[(cx, cy + 1)], numbers[(cx + 1, cy + 1)]
            c, d = numbers[(cx + 1, cy)], numbers[(cx, cy)]
            front += [a, b, c, a, c, d]
            back += [count + a, count + c, count + b, count + a, count + d, count + c]
    if 2 * count > 65535:
        sys.exit("closing_art: the sword's solid has too many vertices")
    with open(mesh_target, "wb") as file:
        file.write(struct.pack("<3I", 2 * count, len(front), len(back)))
        for side in (1.0, -1.0):
            for x, y, z, normal, u, v in vertices:
                file.write(struct.pack("<8f", x, y, side * z, normal[0], normal[1], side * normal[2], u, v))
        file.write(struct.pack(f"<{len(front)}H", *front))
        file.write(struct.pack(f"<{len(back)}H", *back))


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: closing_art.py ART_FOLDER DATA_FOLDER")
    art, data = sys.argv[1], sys.argv[2]
    sword = make_sword(find(art, "08_"), f"{data}/SWORD.RGBA")
    make_sword_model(sword, f"{data}/SWORD.MESH", f"{data}/SWORD_NORMALS.RGBA")


main()
