#!/usr/bin/env python3
# SPDX-License-Identifier: Unlicense
# SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

"""Writes assets/art/1993/NN.png: the 1993 pictures the remaster falls back on where no redrawn picture is in assets/art/
(src/render/picture.cpp). Decoded from the 1993 data (make data) where this script knows the format, else taken from
the screen captures given with --captures (NN_name_original.png). VGA pixels were not square (320 x 200 filled a 4:3
monitor, so a pixel was 1.2 times as tall as wide): each picture is resized to square pixels, so its width over its
height is its shape on screen. Needs Pillow; run by hand, its output is committed.

    python3 tools/original_pictures.py [--captures DIR]"""

import glob
import os
import struct
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DATA = os.path.join(ROOT, 'build', 'data')
OUT = os.path.join(ROOT, 'assets', 'art', '1993')
VGA_PIXEL_HEIGHT = 1.2


def palette_of(raw, offset, count=256):
    """A VGA palette (6 bits a channel) as Pillow's 8-bit one."""
    return [min(255, value * 255 // 63) for value in raw[offset:offset + count * 3]]


def indexed(pixels, width, height, palette):
    image = Image.new('P', (width, height))
    image.putdata(pixels[:width * height])
    image.putpalette(palette + [0] * (768 - len(palette)))
    return image.convert('RGB')


def square(image, pixel_height):
    """Resized to square pixels, never losing a row: pixels shorter than wide widen the picture instead."""
    if pixel_height < 1.0:
        return image.resize((round(image.width / pixel_height), image.height), Image.LANCZOS)
    return image.resize((image.width, round(image.height * pixel_height)), Image.LANCZOS)


def run_length_rows(raw):
    """The 1993 'P' pictures (BEG/READP.C's format): a header, a palette, then rows of run-length packed bytes."""
    _, width, height, colours, add = struct.unpack('<5h', raw[:10])
    palette = palette_of(raw, 16, colours)
    pixels = []
    position = add * 16
    for _ in range(height):
        length = struct.unpack('<H', raw[position:position + 2])[0]
        position += 2
        end = position + length
        row = []
        while position < end:
            value = raw[position]
            position += 1
            if value & 0x80:
                count = (value & 0x7F) or 256
                row += [raw[position]] * count
                position += 1
            else:
                row.append(value)
        pixels += (row + [0] * width)[:width]
    return indexed(pixels, width, height, palette)


def from_data():
    pictures = {}
    raw = open(os.path.join(DATA, 'ALKU_HZPIC.BIN'), 'rb').read()
    # The horizon: 640 x 150 of a 640-wide picture, scrolled through the 320-wide screen.
    pictures[1] = square(indexed(list(raw[784:784 + 640 * 150]), 640, 150, palette_of(raw, 16)), VGA_PIXEL_HEIGHT)
    # The title: 320 x 400, in a mode whose pixels are 0.6 times as tall as wide.
    pictures[3] = square(run_length_rows(open(os.path.join(DATA, 'BEG_PIC.BIN'), 'rb').read()), VGA_PIXEL_HEIGHT / 2)
    # The forest: the tree opaque, the hills behind it (colours 0 to 31, which MNTSCRL faded in later) transparent, as the
    # remaster draws its own hills behind the tree.
    raw = open(os.path.join(DATA, 'MNT_HBACK.BIN'), 'rb').read()
    indices = list(raw[778:778 + 64000])
    forest = indexed(indices, 320, 200, palette_of(raw, 10)).convert('RGBA')
    forest.putalpha(Image.frombytes('L', (320, 200), bytes(0 if index < 32 else 255 for index in indices)))
    pictures[5] = square(forest, VGA_PIXEL_HEIGHT)
    # The face as the 1993 release shipped it (make data takes it from the port's third_party/FC-1993).
    raw = open(os.path.join(DATA, 'LENS_EXB.BIN'), 'rb').read()
    pictures[6] = square(indexed(list(raw[784:784 + 64000]), 320, 200, palette_of(raw, 16)), VGA_PIXEL_HEIGHT)
    return pictures


def main():
    os.makedirs(OUT, exist_ok=True)
    pictures = from_data()
    if '--captures' in sys.argv:
        captures = sys.argv[sys.argv.index('--captures') + 1]
        for path in sorted(glob.glob(os.path.join(captures, '[0-9][0-9]_*_original.png'))):
            number = int(os.path.basename(path)[:2])
            if number not in pictures and '_1993_' not in path:
                pictures[number] = square(Image.open(path).convert('RGB'), VGA_PIXEL_HEIGHT)
    for number, image in sorted(pictures.items()):
        image.save(os.path.join(OUT, f'{number:02d}.png'), optimize=True)
        print(f'{number:02d}.png {image.width} x {image.height}')


main()
