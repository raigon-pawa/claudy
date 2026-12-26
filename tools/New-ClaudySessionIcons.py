#!/usr/bin/env python3
"""Draws the tab icon of Claude Code sessions that are connected to Remote Control.

    python tools/New-ClaudySessionIcons.py [output folder]

Needs Pillow. The artwork is original to Claudy and, like this script, under the MIT license. It
has the same speech bubble as ClaudeCode.png, but in another colour and with radio waves.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw

SIZE = 32
SCALE = 16
BUBBLE = (74, 128, 230)
CREAM = (250, 246, 240)


def remote_icon():
    big = SIZE * SCALE
    image = Image.new('RGBA', (big, big), BUBBLE + (0,))
    d = ImageDraw.Draw(image)

    def s(*values):
        return [round(v * SCALE) for v in values]

    d.rounded_rectangle(s(1, 2, 31, 25), 6 * SCALE, fill=BUBBLE + (255,))
    d.polygon(s(8, 24, 15, 24, 8, 31), fill=BUBBLE + (255,))

    # The prompt, with round ends.
    width = 3
    points = [(7, 8), (13, 13.5), (7, 19)]
    d.line([tuple(s(*p)) for p in points], fill=CREAM + (255,), width=width * SCALE, joint='curve')
    for x, y in points:
        d.ellipse(s(x - width / 2, y - width / 2, x + width / 2, y + width / 2), fill=CREAM + (255,))

    # The waves spread to the upper right from a dot.
    cx, cy = 17.5, 19
    d.ellipse(s(cx - 2, cy - 2, cx + 2, cy + 2), fill=CREAM + (255,))
    for radius in (6, 10.5):
        d.arc(s(cx - radius, cy - radius, cx + radius, cy + radius), 275, 355, fill=CREAM + (255,), width=round(2.4 * SCALE))

    return image.resize((SIZE, SIZE), Image.Resampling.BOX)


def main():
    root = Path(__file__).resolve().parent.parent
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else root / 'src/cascadia/CascadiaPackage/ProfileGeneratorIcons'
    out.mkdir(parents=True, exist_ok=True)
    remote_icon().save(out / 'ClaudeCodeRemote.png', optimize=True)


if __name__ == '__main__':
    main()
