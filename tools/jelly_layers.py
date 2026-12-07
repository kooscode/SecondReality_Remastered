# SPDX-License-Identifier: Unlicense
# SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

# JPLOGO's picture (picture 09, the rider on the white horse) split into depth layers at build time (the Makefile's
# part_pictures), for the parallax, the storm and the lights of src/parts/jelly_picture.cpp:
#
# - JP_BACK.RGB, 1024 x 512 texels for the whole 16:9 picture: the stormy sky, the rider and her horse painted out (each
#   hole filled from coarser and coarser averages of what is round it) and softened a little as a lens's depth of
#   field would.
# - JP_FRONT.RGBA, 1024 x 1024 texels for the whole picture: the rider, her sword and her horse, their alpha the matte.
#   It is made at 1024 x 612 (the picture's size on the screen) and stretched to 1024 rows, so it is drawn sharp without
#   mipmaps.
# - JP_LIGHTS.RGB, 1024 x 512 texels for the whole picture: in red the rim of the matte that the storm's light reaches
#   (its top and its sides), in green the steel (her armour and her sword), brighter where it shines.
# - JP_LIGHTS.RGB's blue: the blade, where the sword's glint may shine.
# - JP_BLADE.BIN, BLADE_POINTS points (across and down, 0 to 1 over the picture, little-endian floats): the blade's
#   middle line from the guard to the tip, the path the glint runs, made from the same measurements as the matte.
# - JP_WIND.BIN, 65 x 49 bytes: how much the wind moves each vertex of the part's 64 x 48 grid (her hair, the mane, the
#   tail), 0 to 255.
# - JP_BACKDROP.RGB, 128 x 64 texels: the whole picture blurred, the backdrop behind it.
#
# Both colour layers are graded as a film's would be: a little more contrast, cool shadows, warm highlights.
#
# The matte is a hand-traced outline (OUTLINE, CHAINS; pixels of the picture at 1280 x 720) refined near its edge: each
# pixel there is given to the rider or to the sky by which of the two it is closer to in colour, the two averaged from
# what lies clearly inside and clearly outside the outline nearby. Within LOOSE (her hair, the mane, the tail) the band
# is wider, so loose strands against the sky are found by colour.
#
# Usage: jelly_layers.py PICTURE DATA_FOLDER [PREVIEW_FOLDER]. Needs Pillow.

import math
import os
import struct
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageMath

WIDTH = 1280
HEIGHT = 720
SCALE = 2

# The rider and her horse, clockwise from the top of her head.
OUTLINE = [
    # Her hair's top and right side, her shoulder, the top of her sword arm and her hand.
    (430, 36), (455, 40), (475, 52), (490, 68), (500, 90), (505, 120), (510, 150), (512, 180), (518, 205), (530, 218),
    (545, 228), (570, 228), (595, 232), (615, 232), (633, 230), (655, 228), (672, 240),
    # Her hand's underside, the grip down to its pommel and back, the underside of her arm, her side.
    (670, 264), (660, 274), (650, 282), (634, 284), (614, 295), (590, 311), (566, 325), (546, 337), (528, 340),
    (525, 333), (532, 322), (540, 318), (560, 306), (580, 295), (604, 281), (590, 286), (570, 290), (550, 290),
    (530, 289), (527, 300), (527, 320),
    (522, 345), (520, 375), (517, 400), (518, 433), (520, 460), (522, 470),
    # The mane's wisps up to the ear, the mane over the head, the muzzle, the throat and the chest.
    (543, 495), (560, 462), (578, 415), (600, 378), (625, 350), (665, 310), (700, 282), (740, 252), (780, 236),
    (800, 222), (812, 205), (800, 168), (830, 172), (850, 178), (870, 165), (885, 140), (905, 122), (930, 125), (960, 130),
    (985, 145), (1000, 158), (1050, 155), (1100, 158), (1140, 170), (1160, 200), (1160, 222), (1145, 250),
    (1130, 270), (1105, 280), (1080, 290), (1040, 322), (980, 365), (950, 395), (930, 440), (922, 490), (912, 540),
    (905, 590), (907, 630),
    # The raised foreleg, the bottom of the picture, the tail, the horse's back.
    (940, 630), (980, 640), (1005, 665), (1025, 695), (1037, 720), (0, 720), (0, 640), (30, 630), (70, 638),
    (110, 622), (150, 618), (175, 636), (200, 622), (240, 604), (290, 588), (338, 583),
    # Her thigh, the strap at her belt, her waist, the hair hanging below her arm.
    (342, 560), (347, 535), (345, 520), (330, 535), (317, 530), (318, 505), (325, 490), (350, 480), (365, 470),
    (373, 457), (380, 440), (370, 445), (355, 442), (340, 425), (320, 440), (305, 448), (290, 425), (265, 405),
    (250, 380),
    # Her left arm down to her fist and back up, her hair's left side.
    (247, 372), (215, 395), (180, 417), (165, 435), (160, 455), (150, 475), (140, 485), (120, 488), (100, 482),
    (93, 465), (95, 445), (105, 432), (125, 410), (140, 395), (150, 372), (170, 350), (160, 325), (150, 300),
    (138, 278), (128, 250), (125, 220), (133, 195), (150, 170), (175, 145), (200, 125), (225, 108), (250, 92),
    (280, 82), (310, 74), (340, 62), (370, 50), (400, 42),
]

# The sword's blade: its axis from the guard to the tip, and its edges measured across it from there (pixels, positive
# down and right) at shares of the way along: the top edge from the table, the bottom edge 38 - 33 x the share.
BLADE_BASE = (690.0, 212.0)
BLADE_TIP = (1016.0, 32.0)
BLADE_TOP_EDGE = [(0.0, 0.0), (0.15, -0.5), (0.2, -0.5), (0.3, -1.5), (0.35, -3.0), (0.45, -3.5), (0.55, -5.0),
                  (0.65, -7.0), (0.75, -7.5), (0.85, -7.25), (0.9, -6.5), (0.95, -4.25), (0.975, -3.0)]

# The guard, clockwise from the foot of its upright prong: the prong, into the blade, the lower prong, the small prong
# under her hand, the curl above her fist.
GUARD = [
    (669, 218), (670, 200), (671, 182), (673, 164), (681, 144), (683, 148), (682, 170), (686, 188), (690, 204),
    (720, 205), (740, 215), (736, 224), (724, 230), (712, 238), (714, 246), (724, 266), (732, 284), (728, 282),
    (716, 270), (706, 258), (702, 254), (694, 256), (690, 270), (687, 278), (678, 266), (676, 256), (666, 240),
    (663, 226), (660, 220), (660, 215), (665, 215),
]


# A point of the blade share of the way from its base to its tip, offset pixels across it (positive down and right).
def blade_point(share, offset):
    length = math.hypot(BLADE_TIP[0] - BLADE_BASE[0], BLADE_TIP[1] - BLADE_BASE[1])
    across = (-(BLADE_TIP[1] - BLADE_BASE[1]) / length, (BLADE_TIP[0] - BLADE_BASE[0]) / length)
    return (BLADE_BASE[0] + (BLADE_TIP[0] - BLADE_BASE[0]) * share + across[0] * offset,
            BLADE_BASE[1] + (BLADE_TIP[1] - BLADE_BASE[1]) * share + across[1] * offset)


def blade_bottom_edge(share):
    return 38.0 - 33.0 * share


def blade_top_edge(share):
    for (start, top), (end, next_top) in zip(BLADE_TOP_EDGE, BLADE_TOP_EDGE[1:]):
        if start <= share <= end:
            return top + (next_top - top) * (share - start) / (end - start)
    return BLADE_TOP_EDGE[-1][1]


# The blade's outline: along its top edge to the tip, back along its bottom edge.
def blade_outline():
    top = [blade_point(share, offset) for share, offset in BLADE_TOP_EDGE]
    bottom = [blade_point(index / 20.0, blade_bottom_edge(index / 20.0)) for index in range(0, 20)]
    return top + [blade_point(1.0, -1.0)] + list(reversed(bottom))


# The glint's path: the middle of the blade from just past the guard to just short of the tip.
BLADE_POINTS = 16
GLINT_START = 0.08
GLINT_END = 0.96


def blade_path():
    path = []
    for index in range(BLADE_POINTS):
        share = GLINT_START + (GLINT_END - GLINT_START) * index / (BLADE_POINTS - 1)
        x, y = blade_point(share, (blade_top_edge(share) + blade_bottom_edge(share)) / 2.0)
        path += [x / WIDTH, y / HEIGHT]
    return path


SWORD = [blade_outline(), GUARD]

# The chains against the sky, as lines this many pixels wide: from her fist to her waist, and the loop hanging from
# the bit.
CHAINS = [
    (14, [(118, 478), (180, 483), (260, 484), (320, 483), (380, 482)]),
    (12, [(1092, 292), (1075, 335), (1060, 365), (1020, 405), (970, 435), (935, 445)]),
]

# Where strands stand loose against the sky: her hair, the mane, the tail.
HAIR = [(400, 30), (500, 60), (525, 210), (470, 230), (420, 210), (380, 80), (330, 300), (390, 330), (380, 450),
        (300, 460), (230, 400), (100, 330), (100, 200), (160, 120), (300, 55)]
MANE = [(520, 500), (560, 400), (640, 300), (760, 255), (800, 230), (880, 150), (960, 115), (990, 155), (900, 300),
        (760, 470)]
TAIL = [(0, 600), (200, 590), (250, 640), (150, 720), (0, 720)]
LOOSE = [HAIR, MANE, TAIL]

# Where her hair stands against the dark sky, found there by its colour alone (gold against blue grey): left of her head
# above her arm, below her arm, above her head.
HAIR_BY_COLOUR = [
    [(100, 90), (330, 45), (385, 38), (300, 150), (255, 215), (245, 300), (200, 335), (150, 352), (95, 300)],
    [(247, 380), (300, 342), (352, 334), (368, 440), (330, 455), (250, 425)],
    [(300, 25), (525, 25), (528, 200), (508, 208), (495, 92), (440, 52), (330, 72)],
]


# Her face, which the wind must not move.
FACE = [(395, 70), (480, 80), (500, 215), (430, 235), (390, 160)]

# The steel: her pauldrons and breastplate, her wristband, the sword.
STEEL = [
    [(250, 210), (330, 200), (450, 195), (530, 215), (535, 330), (500, 345), (440, 330), (390, 390), (300, 360),
     (240, 300)],
    [(585, 215), (612, 210), (615, 260), (585, 262)],
    [(655, 140), (1025, 22), (1025, 45), (740, 290), (540, 345), (525, 325), (640, 220)],
]


def polygon_mask(points, size):
    mask = Image.new("L", size, 0)
    scale = size[0] / WIDTH
    ImageDraw.Draw(mask).polygon([(x * scale, y * scale) for x, y in points], fill=255)
    return mask


def polygons_mask(polygons, size):
    mask = Image.new("L", size, 0)
    for points in polygons:
        mask = ImageChops.lighter(mask, polygon_mask(points, size))
    return mask


# The traced matte at the picture's size: the outline, the sword and the chains.
def traced_matte(size):
    scale = size[0] / WIDTH
    matte = ImageChops.lighter(polygon_mask(OUTLINE, size), polygons_mask(SWORD, size))
    draw = ImageDraw.Draw(matte)
    for width, points in CHAINS:
        draw.line([(x * scale, y * scale) for x, y in points], fill=255, width=int(width * scale), joint="curve")
    return matte


# A local average of picture's colours where weight is set, over radius pixels: each channel as a float image.
def local_average(channels, weight, radius):
    spread = weight.filter(ImageFilter.GaussianBlur(radius)).convert("F")
    averages = []
    for channel in channels:
        weighted = ImageChops.multiply(channel, weight).filter(ImageFilter.GaussianBlur(radius)).convert("F")
        averages.append(ImageMath.eval("a * 255.0 / max(b, 0.5)", a=weighted, b=spread))
    return averages


# The traced matte refined within reach pixels of its edge by colour: the share of the sky's colour distance a pixel
# has, against the rider's and the sky's local averages.
def refined_matte(picture, traced, reach):
    inside = traced.filter(ImageFilter.MinFilter(2 * reach + 1))
    outside = ImageChops.invert(traced.filter(ImageFilter.MaxFilter(2 * reach + 1)))
    channels = picture.split()
    rider = local_average(channels, inside, reach * 3)
    sky = local_average(channels, outside, reach * 3)
    floats = [channel.convert("F") for channel in channels]
    to_rider = ImageMath.eval("(r - a) ** 2 + (g - b) ** 2 + (bl - c) ** 2", r=floats[0], g=floats[1], bl=floats[2],
                              a=rider[0], b=rider[1], c=rider[2])
    to_sky = ImageMath.eval("(r - a) ** 2 + (g - b) ** 2 + (bl - c) ** 2", r=floats[0], g=floats[1], bl=floats[2],
                            a=sky[0], b=sky[1], c=sky[2])
    share = ImageMath.eval("min(max((t2 / max(t1 + t2, 1.0) - 0.5) * 3.0 + 0.5, 0.0), 1.0) * 255.0", t1=to_rider,
                           t2=to_sky)
    share = share.convert("L").filter(ImageFilter.MedianFilter(3))
    # Within the band the colours decide; well inside and outside the outline does.
    band = ImageChops.subtract(ImageChops.invert(outside), inside)
    return Image.composite(share, traced, band)


# How golden each pixel is: hair and skin are much redder than blue, the storm's sky a little bluer than red.
def golden(picture):
    red, _, blue = [channel.convert("F") for channel in picture.split()]
    return ImageMath.eval("min(max((r - b - 8.0) * 9.0, 0.0), 255.0)", r=red, b=blue).convert("L")


def matte_of(picture):
    traced = traced_matte(picture.size)
    narrow = refined_matte(picture, traced, 6)
    wide = refined_matte(picture, traced, 22)
    loose = polygons_mask(LOOSE, picture.size).filter(ImageFilter.GaussianBlur(20))
    matte = Image.composite(wide, narrow, loose)
    by_colour = polygons_mask(HAIR_BY_COLOUR, picture.size).filter(ImageFilter.GaussianBlur(6))
    matte = Image.composite(golden(picture).filter(ImageFilter.MedianFilter(3)), matte, by_colour)
    # The sword is measured, and as bright as the clouds behind it: its outline is drawn as it is, a few pixels round.
    near_sword = polygons_mask(SWORD, picture.size).filter(ImageFilter.MaxFilter(4 * SCALE + 1))
    matte = Image.composite(traced.filter(ImageFilter.GaussianBlur(0.7 * SCALE)), matte, near_sword.filter(ImageFilter.GaussianBlur(SCALE)))
    return matte.filter(ImageFilter.GaussianBlur(0.8))


# The picture's colours where mask is set carried into the rest: each empty pixel takes the average of the nearest
# coarser level that had colour round it.
def fill_from_surroundings(picture, mask):
    layered = picture.convert("RGB").copy()
    layered.putalpha(mask)
    levels = [layered]
    while min(levels[-1].size) > 2:
        level = levels[-1]
        levels.append(level.resize((max(1, level.width // 2), max(1, level.height // 2)), Image.BOX))
    filled = levels[-1].copy()
    filled.putalpha(255)
    for level in reversed(levels[:-1]):
        filled = filled.resize(level.size, Image.BILINEAR)
        alpha = level.getchannel("A").point(lambda value: min(255, value * 4))
        sharp = level.copy()
        sharp.putalpha(alpha)
        filled = Image.alpha_composite(filled, sharp)
    return filled.convert("RGB")


# A film's grade: an S curve for contrast, shadows pushed towards teal, highlights towards warm.
def graded(picture, contrast, cool):
    def curve(offset, gain):
        def apply(value):
            share = value / 255.0
            curved = share + contrast * (share - 0.5) * share * (1.0 - share) * 4.0
            shadow = (1.0 - share) ** 2
            highlight = share ** 2
            curved += offset[0] * shadow + offset[1] * highlight
            return max(0, min(255, int(round(255.0 * curved * gain))))
        return apply
    red, green, blue = picture.split()
    red = red.point(curve((-0.035 * cool, 0.02), 1.0))
    green = green.point(curve((0.0, 0.005), 1.0))
    blue = blue.point(curve((0.045 * cool, -0.025), 1.0))
    return Image.merge("RGB", (red, green, blue))


# Matte pixels whose neighbour towards the storm's light (up, up left, up right, and either side) is sky.
def rim_light(matte, size):
    lit = Image.new("L", matte.size, 0)
    step = max(2, matte.width // 640)
    for offset_x, offset_y, weight in ((0, 2, 1.0), (-2, 1, 0.85), (2, 1, 0.85), (-2, 0, 0.5), (2, 0, 0.5)):
        shifted = ImageChops.offset(matte, -offset_x * step, offset_y * step)
        edge = ImageChops.subtract(matte, shifted).point(lambda value, weight=weight: int(value * weight))
        lit = ImageChops.lighter(lit, edge)
    return lit.filter(ImageFilter.GaussianBlur(step * 0.7)).resize(size, Image.LANCZOS)


# The steel: grey (little colour) and bright, within STEEL, brighter where it shines.
def steel_shine(picture, matte, size):
    red, green, blue = [channel.convert("F") for channel in picture.split()]
    shine = ImageMath.eval("min(max((r + g + b) / 3.0 - 60.0, 0.0) * 2.2, 255.0) * "
                           "max(1.0 - (max(r, max(g, b)) - min(r, min(g, b))) / 70.0, 0.0)", r=red, g=green, b=blue)
    shine = ImageChops.multiply(shine.convert("L"), matte)
    region = polygons_mask(STEEL, matte.size).filter(ImageFilter.GaussianBlur(matte.width / 400))
    shine = ImageChops.multiply(shine, region)
    return shine.filter(ImageFilter.GaussianBlur(0.8)).resize(size, Image.LANCZOS)


# How much the wind moves each grid vertex: the loose strands, not her face, smoothed so the grid bends gently.
def wind_weights():
    size = (WIDTH // 4, HEIGHT // 4)
    loose = polygons_mask(LOOSE, size)
    face = polygon_mask(FACE, size).filter(ImageFilter.MaxFilter(9))
    weights = ImageChops.subtract(loose, face).filter(ImageFilter.GaussianBlur(5))
    return weights.resize((65, 49), Image.BILINEAR)


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: jelly_layers.py PICTURE DATA_FOLDER [PREVIEW_FOLDER]")
    picture = Image.open(sys.argv[1]).convert("RGB").resize((WIDTH * SCALE, HEIGHT * SCALE), Image.LANCZOS)
    matte = matte_of(picture)
    rider = matte.point(lambda value: 255 if value > 8 else 0).filter(ImageFilter.MaxFilter(9))
    sky = fill_from_surroundings(picture, ImageChops.invert(rider)).filter(ImageFilter.GaussianBlur(2.5))
    back = graded(sky.resize((1024, 512), Image.LANCZOS), 0.25, 1.0)

    solid = matte.point(lambda value: 255 if value > 160 else 0)
    front_colour = graded(fill_from_surroundings(picture, solid), 0.3, 0.7)
    front = front_colour.resize((1024, 612), Image.LANCZOS).resize((1024, 1024), Image.BILINEAR)
    front.putalpha(matte.resize((1024, 612), Image.LANCZOS).resize((1024, 1024), Image.BILINEAR))

    rim = rim_light(matte, (1024, 512))
    steel = steel_shine(picture, matte, (1024, 512))
    blade = polygon_mask(blade_outline(), picture.size).filter(ImageFilter.GaussianBlur(SCALE * 0.7)).resize((1024, 512), Image.LANCZOS)
    lights = Image.merge("RGB", (rim, steel, blade))
    backdrop = graded(picture.resize((128, 64), Image.BOX).filter(ImageFilter.GaussianBlur(2.0)), 0.2, 1.0)

    os.makedirs(sys.argv[2], exist_ok=True)
    with open(os.path.join(sys.argv[2], "JP_BLADE.BIN"), "wb") as file:
        file.write(struct.pack("<%df" % (2 * BLADE_POINTS), *blade_path()))
    for name, image in (("JP_BACK.RGB", back), ("JP_FRONT.RGBA", front), ("JP_LIGHTS.RGB", lights),
                        ("JP_WIND.BIN", wind_weights()), ("JP_BACKDROP.RGB", backdrop)):
        with open(os.path.join(sys.argv[2], name), "wb") as file:
            file.write(image.tobytes())
    if len(sys.argv) > 3:
        preview = sys.argv[3]
        os.makedirs(preview, exist_ok=True)
        back.resize((WIDTH, HEIGHT)).save(os.path.join(preview, "back.png"))
        placed = front.resize((WIDTH, HEIGHT))
        placed.save(os.path.join(preview, "front.png"))
        lights.resize((WIDTH, HEIGHT)).save(os.path.join(preview, "lights.png"))
        wind_weights().resize((WIDTH, HEIGHT)).save(os.path.join(preview, "wind.png"))
        check = Image.new("RGB", (WIDTH, HEIGHT), (255, 0, 255))
        check.paste(placed, (0, 0), placed)
        check.save(os.path.join(preview, "front_on_magenta.png"))
        composite = back.resize((WIDTH, HEIGHT))
        composite.paste(placed, (0, 0), placed)
        composite.save(os.path.join(preview, "composite.png"))


if __name__ == "__main__":
    main()
