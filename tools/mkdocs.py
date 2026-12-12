#!/usr/bin/env python3
"""Makes the pictures of the README (docs/*.png, docs/demo.gif) from the simulator's renders.

  cd sim && make && cd .. && tools/mkdocs.py

Needs Pillow and the Noto Sans fonts (the same ones tools/mkfonts.py uses).
"""
import os

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "docs")
SIM = os.path.join(ROOT, "sim", "out")
NOTO = "/usr/share/fonts/noto/NotoSans-%s.ttf"

BG = (13, 17, 23)
BG2 = (17, 26, 40)
FRAME = (38, 44, 54)
TEXT = (238, 241, 245)
TEXT2 = (149, 159, 174)
TEXT3 = (100, 108, 120)
ACCENT = (90, 169, 255)


def font(weight, size):
    return ImageFont.truetype(NOTO % weight, size)


def scene(name, scale):
    im = Image.open(os.path.join(SIM, name + ".ppm")).convert("RGB")
    return im.resize((240 * scale, 135 * scale), Image.NEAREST)


def device(name, scale, pad):
    """The screen in a rounded bezel, like the Cardputer's."""
    s = scene(name, scale)
    w, h = s.width + 2 * pad, s.height + 2 * pad
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle((0, 0, w - 1, h - 1), radius=pad * 2, fill=FRAME)
    d.rounded_rectangle((3, 3, w - 4, h - 4), radius=pad * 2 - 3, fill=(8, 12, 16))
    im.paste(s, (pad, pad))
    return im


def banner():
    im = Image.new("RGB", (1280, 440), BG)
    d = ImageDraw.Draw(im)
    d.ellipse((780, -420, 1780, 580), fill=BG2)
    d.text((80, 112), "Pusk", font=font("Bold", 120), fill=TEXT)
    d.text((84, 256), "Firmware launcher and shop for", font=font("Medium", 34), fill=TEXT2)
    d.text((84, 298), "M5Stack Cardputer", font=font("Bold", 34), fill=ACCENT)
    d.text((84, 358), "any .bin from SD · instant restarts · shop over Wi-Fi",
           font=font("Medium", 21), fill=TEXT2)
    dev = device("70-shop-row", 2, 16)
    im.paste(dev, (1280 - dev.width - 80, (440 - dev.height) // 2), dev)
    im.save(os.path.join(OUT, "banner.png"))


def cover():
    scene("01-list", 3).save(os.path.join(OUT, "cover.png"))


def screens():
    names = ["70-shop-row", "11-menu", "41-progress", "shop-01-catalog", "shop-04-search", "shop-42-busy-download"]
    gap, scale = 12, 2
    w, h = 240 * scale, 135 * scale
    im = Image.new("RGB", (3 * w + 4 * gap, 2 * h + 3 * gap), (24, 27, 33))
    for i, n in enumerate(names):
        im.paste(scene(n, scale), (gap + (i % 3) * (w + gap), gap + (i // 3) * (h + gap)))
    im.save(os.path.join(OUT, "screens.png"))


def demo():
    steps = [
        ("70-shop-row", "Your firmware, straight from the SD card"),
        ("11-menu", "Tab: everything you can do with it"),
        ("41-progress", "The first start copies it into flash"),
        ("44-launch", "From then on it starts in a second"),
        ("shop-01-catalog", "The shop: 700+ Cardputer firmware"),
        ("shop-04-search", "Just type to search"),
        ("shop-42-busy-download", "Downloads over Wi-Fi, checked as they arrive"),
        ("shop-16-done-dialog", "…and starts it right away"),
    ]
    frames = []
    for name, caption in steps:
        im = Image.new("RGB", (560, 380), BG)
        dev = device(name, 2, 20)
        im.paste(dev, ((560 - dev.width) // 2, 20), dev)
        d = ImageDraw.Draw(im)
        f = font("Bold", 22)
        tw = d.textlength(caption, font=f)
        d.text(((560 - tw) / 2, 340), caption, font=f, fill=TEXT)
        frames.append(im.convert("P", palette=Image.ADAPTIVE, colors=128))
    frames[0].save(os.path.join(OUT, "demo.gif"), save_all=True, append_images=frames[1:], duration=1700, loop=0)


os.makedirs(OUT, exist_ok=True)
banner()
cover()
screens()
demo()
print("docs/: banner.png cover.png screens.png demo.gif")
