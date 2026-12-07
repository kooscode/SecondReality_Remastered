# SPDX-License-Identifier: Unlicense
# SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

# TECHNO's troll (picture 04) split into depth layers at build time (the Makefile's part_pictures), for the parallax,
# the snow between the layers and the lights of src/parts/troll_scene.cpp:
#
# - TROLL_BACK.RGBA, 1024 x 1024 texels for the whole 16:9 picture: the sky and the mountains, the troll and his rock
#   painted out (each hole filled from coarser and coarser averages of what is round it) and softened a little as a
#   lens's depth of field would. Its alpha is 0 in the sky and 255 on the mountains, so stars drawn first show only in
#   the sky.
# - TROLL_FRONT.RGBA, 1024 x 1024 texels for FRONT_BOX of the picture: the troll and his rock, their alpha the matte.
# - TROLL_RIM.RGB and TROLL_SHINE.RGB, grey, 512 x 512 texels for FRONT_BOX: the troll's rim (the edge of the matte
#   facing the sky's light, up left and up right) and the shine of his armour (its blue steel, brighter where it is
#   lit, above the rock).
#
# The matte is a hand-traced outline (OUTLINE, HOLES; pixels of the picture at 1280 x 720) refined near its edge: each
# pixel there is given to the troll or to the background by which of the two it is closer to in colour, the two
# averaged from what lies clearly inside and clearly outside the outline nearby.
#
# Usage: troll_layers.py PICTURE DATA_FOLDER [PREVIEW_FOLDER]. Needs Pillow.

import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageMath

WIDTH = 1280
HEIGHT = 720
FRONT_BOX = (256, 0, 1120, 720)

# The troll and his rock, clockwise from the tuft on his head.
OUTLINE = [
    (636, 6), (652, 5), (663, 22), (661, 40), (690, 48), (705, 60), (716, 65), (712, 85), (707, 100),
    (720, 104), (745, 99), (772, 110), (790, 130), (830, 147), (852, 180), (866, 215), (882, 255), (895, 300),
    (905, 320), (898, 345), (892, 365), (905, 385), (907, 445), (894, 480), (872, 493), (842, 497), (836, 505),
    (845, 520), (875, 524), (925, 540), (940, 560), (936, 585), (970, 595), (1025, 622), (1040, 620), (1060, 630),
    (1085, 660), (1105, 705), (1112, 720),
    (264, 720), (280, 675), (305, 640), (337, 610), (340, 595), (365, 572), (410, 557), (430, 555), (440, 550),
    (437, 520), (420, 492), (405, 470), (407, 425), (402, 405), (385, 365), (377, 320), (385, 300), (410, 235),
    (432, 200), (440, 170), (465, 140), (510, 125), (512, 104), (545, 99), (575, 106), (578, 85), (575, 66),
    (600, 45), (628, 38), (630, 20),
]

# The background seen through gaps: between his left arm and his body, between his legs, between his right arm and
# his body.
HOLES = [
    [(500, 288), (520, 262), (545, 268), (555, 318), (532, 352), (500, 376), (485, 376), (481, 300)],
    [(637, 445), (645, 442), (660, 455), (675, 480), (700, 495), (690, 512), (680, 520), (647, 527), (622, 535),
     (600, 525), (572, 515), (577, 497), (602, 480), (625, 462)],
    [(741, 275), (780, 270), (794, 302), (795, 350), (802, 367), (789, 376), (786, 397), (780, 390), (760, 360),
     (742, 350), (737, 322)],
]

# The mountains' ridge against the sky, left to right; the sky is above it.
RIDGE = [
    (0, 352), (60, 340), (110, 318), (150, 300), (185, 284), (215, 300), (250, 325), (290, 345), (330, 330),
    (360, 315), (420, 330), (470, 315), (500, 300), (525, 298), (560, 320), (760, 318), (790, 330), (850, 350),
    (900, 340), (950, 318), (985, 322), (1020, 345), (1060, 355), (1100, 350), (1130, 362), (1180, 375),
    (1230, 368), (1280, 375), (1280, 720), (0, 720),
]


def polygon_mask(points, scale, size):
    mask = Image.new("L", size, 0)
    ImageDraw.Draw(mask).polygon([(x * scale, y * scale) for x, y in points], fill=255)
    return mask


# The traced matte at the picture's size: the outline less the holes.
def traced_matte(size):
    scale = size[0] / WIDTH
    matte = polygon_mask(OUTLINE, scale, size)
    for hole in HOLES:
        matte = ImageChops.subtract(matte, polygon_mask(hole, scale, size))
    return matte


# A local average of picture's colours where weight is set, over radius pixels: each channel as a float image.
def local_average(channels, weight, radius):
    spread = weight.filter(ImageFilter.GaussianBlur(radius)).convert("F")
    averages = []
    for channel in channels:
        weighted = ImageChops.multiply(channel, weight).filter(ImageFilter.GaussianBlur(radius)).convert("F")
        averages.append(ImageMath.eval("a * 255.0 / max(b, 0.5)", a=weighted, b=spread))
    return averages


# The traced matte refined within reach pixels of its edge by colour: the share of the background's colour distance a
# pixel has, against the troll's and the background's local averages.
def refined_matte(picture, reach):
    traced = traced_matte(picture.size)
    inside = traced.filter(ImageFilter.MinFilter(2 * reach + 1))
    outside = ImageChops.invert(traced.filter(ImageFilter.MaxFilter(2 * reach + 1)))
    channels = picture.split()
    troll = local_average(channels, inside, reach * 3)
    background = local_average(channels, outside, reach * 3)
    floats = [channel.convert("F") for channel in channels]
    to_troll = ImageMath.eval("(r - a) ** 2 + (g - b) ** 2 + (bl - c) ** 2", r=floats[0], g=floats[1], bl=floats[2],
                              a=troll[0], b=troll[1], c=troll[2])
    to_background = ImageMath.eval("(r - a) ** 2 + (g - b) ** 2 + (bl - c) ** 2", r=floats[0], g=floats[1],
                                   bl=floats[2], a=background[0], b=background[1], c=background[2])
    share = ImageMath.eval("min(max((t2 / max(t1 + t2, 1.0) - 0.5) * 3.0 + 0.5, 0.0), 1.0) * 255.0", t1=to_troll,
                           t2=to_background)
    share = share.convert("L").filter(ImageFilter.MedianFilter(3))
    # Within the band the colours decide; well inside and outside the outline does.
    band = ImageChops.subtract(ImageChops.invert(outside), inside)
    matte = Image.composite(share, traced, band)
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


def rim_light(matte, size):
    # Matte pixels whose neighbour towards the light, up left or up right, is background.
    lit = Image.new("L", matte.size, 0)
    step = max(2, matte.width // 300)
    for offset_x in (-step * 2, step * 2):
        shifted = ImageChops.offset(matte, -offset_x, step * 2)
        lit = ImageChops.lighter(lit, ImageChops.subtract(matte, shifted))
    return lit.filter(ImageFilter.GaussianBlur(step * 0.8)).resize(size, Image.LANCZOS)


def armour_shine(front, matte, size):
    red, green, blue = front.split()
    # Blue steel: blue well above red, brighter steel shining more.
    shine = ImageMath.eval("min(max((b - r - 12) * 4, 0), 255) * min(b, 200) / 200.0", r=red.convert("F"),
                           b=blue.convert("F"))
    shine = ImageChops.multiply(shine.convert("L"), matte)
    above_rock = Image.new("L", matte.size, 0)
    ImageDraw.Draw(above_rock).rectangle((0, 0, matte.width, matte.height * 0.72), fill=255)
    shine = ImageChops.multiply(shine, above_rock.filter(ImageFilter.GaussianBlur(matte.height * 0.02)))
    return shine.filter(ImageFilter.GaussianBlur(1.0)).resize(size, Image.LANCZOS)


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: troll_layers.py PICTURE DATA_FOLDER [PREVIEW_FOLDER]")
    picture = Image.open(sys.argv[1]).convert("RGB").resize((WIDTH * 2, HEIGHT * 2), Image.LANCZOS)
    matte = refined_matte(picture, 6)
    troll = matte.point(lambda value: 255 if value > 8 else 0).filter(ImageFilter.MaxFilter(7))
    background_mask = ImageChops.invert(troll)
    background = fill_from_surroundings(picture, background_mask).filter(ImageFilter.GaussianBlur(2.2))
    mountains = polygon_mask(RIDGE, 2, picture.size).filter(ImageFilter.GaussianBlur(6))
    back = background.resize((1024, 1024), Image.LANCZOS)
    back.putalpha(mountains.resize((1024, 1024), Image.LANCZOS))

    box = tuple(value * 2 for value in FRONT_BOX)
    front_matte = matte.crop(box)
    solid = front_matte.point(lambda value: 255 if value > 160 else 0)
    front_colour = fill_from_surroundings(picture.crop(box), solid)
    front = front_colour.resize((1024, 1024), Image.LANCZOS)
    front.putalpha(front_matte.resize((1024, 1024), Image.LANCZOS))
    rim = rim_light(front_matte, (512, 512)).convert("RGB")
    shine = armour_shine(picture.crop(box), front_matte, (512, 512)).convert("RGB")

    os.makedirs(sys.argv[2], exist_ok=True)
    with open(os.path.join(sys.argv[2], "TROLL_BACK.RGBA"), "wb") as file:
        file.write(back.tobytes())
    with open(os.path.join(sys.argv[2], "TROLL_FRONT.RGBA"), "wb") as file:
        file.write(front.tobytes())
    with open(os.path.join(sys.argv[2], "TROLL_RIM.RGB"), "wb") as file:
        file.write(rim.tobytes())
    with open(os.path.join(sys.argv[2], "TROLL_SHINE.RGB"), "wb") as file:
        file.write(shine.tobytes())
    if len(sys.argv) > 3:
        os.makedirs(sys.argv[3], exist_ok=True)
        back.resize((WIDTH, HEIGHT)).save(os.path.join(sys.argv[3], "back.png"))
        front.resize((FRONT_BOX[2] - FRONT_BOX[0], HEIGHT)).save(os.path.join(sys.argv[3], "front.png"))
        Image.merge("RGB", (rim.getchannel(0), shine.getchannel(0), Image.new("L", rim.size, 0))).save(
            os.path.join(sys.argv[3], "light.png"))
        check = Image.new("RGB", (WIDTH, HEIGHT), (255, 0, 255))
        placed = front.resize((FRONT_BOX[2] - FRONT_BOX[0], HEIGHT))
        check.paste(placed, (FRONT_BOX[0], 0), placed)
        check.save(os.path.join(sys.argv[3], "front_on_magenta.png"))


if __name__ == "__main__":
    main()
