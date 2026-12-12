#!/usr/bin/env python3
"""Joins sim/out/*.ppm into contact sheets (out/sheet-N.png), enlarged for a close look.
view.py [scale] [names...]: names filter the scenes by prefix."""
import glob
import os
import sys

from PIL import Image, ImageDraw

here = os.path.dirname(os.path.abspath(__file__))
scale = int(sys.argv[1]) if len(sys.argv) > 1 else 3
only = sys.argv[2:]
files = sorted(glob.glob(os.path.join(here, "out", "*.ppm")))
if only:
    files = [f for f in files if any(os.path.basename(f).startswith(o) for o in only)]
COLS, PER = 2, 6
for n in range(0, len(files), PER):
    part = files[n:n + PER]
    rows = (len(part) + COLS - 1) // COLS
    cw, chh = 240 * scale + 8, 135 * scale + 20
    sheet = Image.new("RGB", (cw * COLS, chh * rows), (60, 60, 70))
    d = ImageDraw.Draw(sheet)
    for i, f in enumerate(part):
        im = Image.open(f).resize((240 * scale, 135 * scale), Image.NEAREST)
        x, y = (i % COLS) * cw + 4, (i // COLS) * chh + 16
        sheet.paste(im, (x, y))
        d.text((x, y - 14), os.path.basename(f)[:-4], fill=(255, 255, 255))
    out = os.path.join(here, "out", f"sheet-{n // PER + 1}.png")
    sheet.save(out)
    print(out)
