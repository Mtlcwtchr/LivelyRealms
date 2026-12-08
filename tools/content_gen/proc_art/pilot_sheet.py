"""LR-246: comparison sheet codex vs procedural (for the user's approval only).

  python pilot_sheet.py recipes/pilot.json out/pilot sheet.png
"""
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
CG = os.path.dirname(HERE)
S = 4


def load_codex(path, size):
    im = Image.open(os.path.join(CG, path)).convert("RGBA")
    if im.width > 300:  # raw codex sheet (ground): downscale to the in-game 32 px/m crop
        im = im.crop((0, 0, im.width // 2, im.height // 2)).resize((size[0] * 2, size[1] * 2), Image.BOX)
        im = im.crop((0, 0) + tuple(size))
    return im


def font(sz):
    for f in ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "DejaVuSans.ttf",
              "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/segoeui.ttf"):   # Cyrillic on Windows too
        try:
            return ImageFont.truetype(f, sz)
        except OSError:
            pass
    return ImageFont.load_default()


def main(recipe, out_dir, dst):
    rec = json.load(open(recipe, encoding="utf-8"))
    items = rec["assets"]
    cols = 4
    cw = 2 * 72 * S + 40; ch = 72 * S + 60
    rows = -(-len(items) // cols)
    W = Image.new("RGB", (cols * cw + 20, rows * ch + 90), (34, 32, 40))
    d = ImageDraw.Draw(W)
    d.text((20, 16), "LR-246: слева codex (нейросеть), справа процедурный генератор (код, зерно)", fill=(235, 225, 200), font=font(30))
    for i, a in enumerate(items):
        x = 20 + (i % cols) * cw; y = 80 + (i // cols) * ch
        pr = Image.open(os.path.join(out_dir, a["name"] + ".png")).convert("RGBA")
        cx = load_codex(a["codex"], pr.size)
        for k, im in enumerate((cx, pr)):
            f = max(1, (72 * S) // max(im.width, im.height))
            im = im.resize((im.width * f, im.height * f), Image.NEAREST)
            bg = Image.new("RGBA", im.size, (52, 50, 60, 255))
            bg.alpha_composite(im)
            W.paste(bg, (x + k * (72 * S + 10), y + 34))
        d.text((x, y + 4), a["name"], fill=(200, 190, 170), font=font(22))
    W.save(dst)


if __name__ == "__main__":
    main(*sys.argv[1:4])
