#!/usr/bin/env python3
"""Draws Claudy's app icons and writes them to res/terminal/images-Dev.

    python tools/New-ClaudyIcons.py [output folder]

Needs Pillow. The artwork is original to Claudy and, like this script, under the MIT license; it
does not derive from the Windows Terminal icons, which are CC BY-ND (see res/LICENSE). The file
names and sizes are the ones upstream's packaging project and WindowsTerminal.rc expect.

The mark is a shell prompt: a lambda followed by a block cursor, on a dark rounded tile.
"""
import io
import struct
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

TILE_TOP = (52, 46, 60)
TILE_BOTTOM = (27, 23, 32)
EDGE = (104, 94, 116)
CORAL = (255, 122, 89)
CREAM = (250, 238, 224)
WHITE = (255, 255, 255)
BLACK = (0, 0, 0)

SCALES = (100, 125, 150, 200, 400)
TARGET_SIZES = (16, 20, 24, 30, 32, 36, 40, 48, 60, 64, 72, 80, 96, 256)
ICO_SIZES = (16, 20, 24, 32, 48, 64, 256)

# Base name -> (width, height, icon size as a share of the height). Start menu tiles want space
# around the icon; the others are icons themselves.
SCALED_ASSETS = {
    'LargeTile': (310, 310, 0.5),
    'LockScreenLogo': (24, 24, 1.0),
    'SmallTile': (71, 71, 0.65),
    'Square150x150Logo': (150, 150, 0.5),
    'Square44x44Logo': (44, 44, 1.0),
    'StoreLogo': (50, 50, 1.0),
    'Wide310x150Logo': (310, 150, 0.5),
}


def icon(size, contrast=None):
    """One square icon. contrast is None, 'black' or 'white' (the high contrast background)."""
    ss = 16 if size <= 64 else 8 if size <= 256 else 4
    big = size * ss
    small = size <= 24

    def layer(draw_shape):
        mask = Image.new('L', (big, big), 0)
        draw_shape(ImageDraw.Draw(mask))
        return mask.resize((size, size), Image.Resampling.BOX)

    def snap(value):  # a fraction of the icon -> supersampled units, on a whole final pixel
        return round(value * size) * ss

    # The mark, as fractions of the icon. Small icons get a bigger mark with heavier strokes.
    if contrast and small:
        left, top, right, bottom, stroke = 0.0, 0.125, 0.64, 0.875, 0.20
        cursor = (0.72, 0.4375, 1.0, 0.875)
    elif small:
        left, top, right, bottom, stroke = 0.125, 0.1875, 0.64, 0.8125, 0.18
        cursor = (0.6875, 0.4375, 0.875, 0.8125)
    else:
        left, top, right, bottom, stroke = 0.19, 0.235, 0.60, 0.765, 0.125
        cursor = (0.645, 0.42, 0.81, 0.765)

    y0, y1 = snap(top), snap(bottom)
    x0, x1, w = left * big, right * big, stroke * big
    # The long stroke leans from an inset top left to the bottom right; the leg meets it halfway.
    head = x0 + (x1 - x0) * 0.10

    def lambda_shape(d):
        lean = (x1 - w - head) / (y1 - y0)
        d.polygon([(head, y0), (head + w, y0), (x1, y1), (x1 - w, y1)], fill=255)
        # The leg stops on the long stroke's centre line, so that it can't poke out on the right.
        joint_y = y0 + (y1 - y0) * 0.42
        joint_x = head + w / 2 + lean * (joint_y - y0)
        slope = (joint_x - (x0 + w / 2)) / (y1 - joint_y)

        def meet(foot):  # where the leg's edge that starts at (foot, y1) reaches that line
            y = (foot + slope * y1 - head - w / 2 + lean * y0) / (lean + slope)
            return foot + slope * (y1 - y), y

        d.polygon([(x0, y1), meet(x0), meet(x0 + w), (x0 + w, y1)], fill=255)

    def cursor_shape(d):
        cx0, cy0, cx1, cy1 = (snap(v) for v in cursor)
        d.rectangle([cx0, cy0, max(cx1, cx0 + 2 * ss) - 1, cy1 - 1], fill=255)

    lambda_mask, cursor_mask = layer(lambda_shape), layer(cursor_shape)

    if contrast:
        colour = WHITE if contrast == 'black' else BLACK
        alpha = ImageChops.lighter(lambda_mask, cursor_mask)
        if not small:
            alpha = ImageChops.lighter(alpha, layer(lambda d: tile(d, big, size, ss, outline_only=True)))
        out = Image.new('RGBA', (size, size), colour + (0,))
        out.putalpha(alpha)
        return out

    gradient = Image.new('RGB', (1, size))
    for y in range(size):
        t = y / max(1, size - 1)
        gradient.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(TILE_TOP, TILE_BOTTOM)))
    out = gradient.resize((size, size))
    if not small:
        # Keeps the tile's edge visible on a dark taskbar.
        out.paste(EDGE, mask=layer(lambda d: tile(d, big, size, ss, outline_only=True)))
    out.paste(CORAL, mask=lambda_mask)
    out.paste(CREAM, mask=cursor_mask)
    out.putalpha(layer(lambda d: tile(d, big, size, ss)))
    return out


def tile(d, big, size, ss, outline_only=False):
    margin = round(size * 0.03) * ss
    box = [margin, margin, big - margin - 1, big - margin - 1]
    radius = big * 0.21
    if outline_only:
        d.rounded_rectangle(box, radius, outline=255, width=max(1, round(size / 64)) * ss)
    else:
        d.rounded_rectangle(box, radius, fill=255)


def asset(width, height, share, contrast=None):
    picture = icon(round(height * share), contrast)
    out = Image.new('RGBA', (width, height), picture.getpixel((0, 0))[:3] + (0,))
    out.paste(picture, ((width - picture.width) // 2, (height - picture.height) // 2))
    return out


def save_png(image, path, contrast):
    # High contrast assets are pure black or white, so grey + alpha is enough.
    (image.convert('LA') if contrast else image).save(path, optimize=True)


def save_ico(path, contrast=None):
    """32-bit bitmaps, with PNG only for 256 px, which is what Windows' own tools write."""
    frames = []
    for size in ICO_SIZES:
        image, data = icon(size, contrast), io.BytesIO()
        if size == 256:
            image.save(data, 'PNG', optimize=True)
            frames.append((size, data.getvalue()))
            continue
        image.save(data, 'DIB')
        dib = bytearray(data.getvalue())
        struct.pack_into('<i', dib, 8, size * 2)  # the height covers the picture and its AND mask
        row = (size + 31) // 32 * 4
        mask = bytearray(row * size)
        alpha = image.getchannel('A')
        for y in range(size):
            for x in range(size):
                if alpha.getpixel((x, size - 1 - y)) == 0:
                    mask[y * row + x // 8] |= 0x80 >> (x % 8)
        frames.append((size, bytes(dib + mask)))

    offset = 6 + 16 * len(frames)
    header, body = bytearray(struct.pack('<HHH', 0, 1, len(frames))), bytearray()
    for size, data in frames:
        header += struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(data), offset + len(body))
        body += data
    path.write_bytes(header + body)


def main():
    root = Path(__file__).resolve().parent.parent
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'res/terminal/images-Dev'
    out.mkdir(parents=True, exist_ok=True)

    for contrast in (None, 'black', 'white'):
        suffix = f'_contrast-{contrast}' if contrast else ''
        for name, (width, height, share) in SCALED_ASSETS.items():
            for scale in SCALES:
                w, h = ((v * scale + 50) // 100 for v in (width, height))
                save_png(asset(w, h, share, contrast), out / f'{name}.scale-{scale}{suffix}.png', contrast)
        for size in TARGET_SIZES:
            for form in ('', '_altform-unplated'):
                path = out / f'Square44x44Logo.targetsize-{size}{form}{suffix}.png'
                save_png(icon(size, contrast), path, contrast)
        save_ico(out / f'terminal{suffix}.ico', contrast)


if __name__ == '__main__':
    main()
