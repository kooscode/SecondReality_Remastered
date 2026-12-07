#!/usr/bin/env python3
# SPDX-License-Identifier: Unlicense
# SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors

"""Prepares the pictures for the console (the Makefile's pictures target): each picture number's redrawn picture
(assets/art/NN_name.png, .jpg or .jpeg) or else its 1993 one (assets/art/1993/NN.png), resized with Lanczos to sides
that are powers of two (smaller sides rounded up, larger ones to the nearest, at most 2048), as the NV2A's compressed
and mipmapped textures need. A redrawn picture on a magenta background (at least two corners magenta) is keyed: each
pixel's share of the key colour taken out and made its transparency, so its edges are soft and keep no magenta. Opaque
pictures are written as NN.jpg, pictures with alpha as NN.png, and each also as NN.dxt, its mipmapped DXT blocks (tools/compress_texture.cpp, the
COMPRESSOR), which the demo loads without decoding or compressing. pictures.txt lists each with its own size, so the
demo draws it at its own shape (src/render/picture.cpp). Needs Pillow.

    python3 tools/prepare_pictures.py OUTPUT_FOLDER COMPRESSOR"""

import glob
import os
import subprocess
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ART = os.path.join(ROOT, 'assets', 'art')
LARGEST_SIDE = 2048


def texture_side(side):
    power = 1
    while power < side:
        power *= 2
    if power <= 1024:
        return power
    if power - side > side - power // 2:
        power //= 2
    return min(power, LARGEST_SIDE)


def sources():
    """Each picture number's file, the redrawn one where there is one, and which it is."""
    found = {}
    for path in sorted(glob.glob(os.path.join(ART, '1993', '[0-9][0-9].png'))):
        found[int(os.path.basename(path)[:2])] = (path, '1993')
    for path in sorted(glob.glob(os.path.join(ART, '[0-9][0-9]_*'))):
        if os.path.splitext(path)[1].lower() in ('.png', '.jpg', '.jpeg'):
            found[int(os.path.basename(path)[:2])] = (path, 'redrawn')
    return found


def is_key_colour(colour):
    red, green, blue = colour[:3]
    return red > green + 80 and blue > green + 60


def key_colour(image):
    """The background's colour when at least two of the picture's corners are magenta, else None."""
    width, height = image.size
    corners = [image.getpixel(point) for point in ((0, 0), (width - 1, 0), (0, height - 1), (width - 1, height - 1))]
    keys = [corner for corner in corners if is_key_colour(corner)]
    if len(keys) < 2:
        return None
    return tuple(sum(key[channel] for key in keys) / len(keys) for channel in range(3))


def chroma_key(image, key):
    """The picture with the key colour taken out: a pixel's share of the key is how far its red and blue stand above its
    green against the key's; that share is subtracted (no magenta fringe) and the rest is its alpha."""
    key_strength = min(key[0] - key[1], key[2] - key[1])
    pixels = []
    for red, green, blue in image.getdata():
        share = min(1.0, max(0.0, min(red - green, blue - green) / key_strength))
        alpha = min(1.0, max(0.0, (0.8 - share) / 0.65))
        if alpha <= 0.0:
            pixels.append((0, 0, 0, 0))
            continue
        kept = max(1.0 - share, 0.05)
        colour = [min(255, max(0, round((value - share * key[channel]) / kept))) for channel, value in enumerate((red, green, blue))]
        if share > 0.03:
            # An edge pixel keeps no red or blue above its green: what is left of the key's spill.
            colour[0] = min(colour[0], colour[1] + 8)
            colour[2] = min(colour[2], colour[1] + 8)
        pixels.append(tuple(colour) + (round(alpha * 255),))
    keyed = Image.new('RGBA', image.size)
    keyed.putdata(pixels)
    return keyed


def compress(source, target, compressor):
    """Writes the texture-sized picture's DXT file unless it is newer than the picture and the compressor."""
    newest_input = max(os.path.getmtime(source), os.path.getmtime(compressor))
    if os.path.exists(target) and os.path.getmtime(target) >= newest_input:
        return
    image = Image.open(source).convert('RGBA')
    transparent = image.getextrema()[3][0] < 255
    subprocess.run([compressor, target, str(image.width), str(image.height), '1' if transparent else '0'], input=image.tobytes(),
                   check=True)


def prepare(number, path, kind, output, compressor):
    """Writes the picture's texture-sized file and its DXT file unless they are newer than their sources and this
    script; returns the names of both and the picture's own size."""
    image = Image.open(path)
    transparent = image.mode in ('RGBA', 'LA', 'PA') or (image.mode == 'P' and 'transparency' in image.info)
    image = image.convert('RGBA' if transparent else 'RGB')
    if transparent and image.getextrema()[3][0] == 255:
        image = image.convert('RGB')
        transparent = False
    key = key_colour(image) if kind == 'redrawn' and not transparent else None
    transparent = transparent or key is not None
    name = f'{number:02d}.png' if transparent else f'{number:02d}.jpg'
    target = os.path.join(output, name)
    newest_input = max(os.path.getmtime(path), os.path.getmtime(os.path.abspath(__file__)))
    if not os.path.exists(target) or os.path.getmtime(target) < newest_input:
        if key is not None:
            image = chroma_key(image, key)
        resized = image.resize((texture_side(image.width), texture_side(image.height)), Image.LANCZOS)
        if transparent:
            resized.save(target)
        else:
            resized.save(target, quality=93, subsampling=0)
    compressed = f'{number:02d}.dxt'
    compress(target, os.path.join(output, compressed), compressor)
    return name, compressed, image.width, image.height


def main():
    output = sys.argv[1]
    compressor = sys.argv[2]
    os.makedirs(output, exist_ok=True)
    lines = []
    wanted = set()
    for number, (path, kind) in sorted(sources().items()):
        name, compressed, width, height = prepare(number, path, kind, output, compressor)
        wanted.add(name)
        wanted.add(compressed)
        lines.append(f'{number:02d} {name} {width} {height} {kind} {compressed}\n')
    for stale in glob.glob(os.path.join(output, '[0-9][0-9].*')):
        if os.path.basename(stale) not in wanted:
            os.remove(stale)
    with open(os.path.join(output, 'pictures.txt'), 'w') as manifest:
        manifest.writelines(lines)


main()
