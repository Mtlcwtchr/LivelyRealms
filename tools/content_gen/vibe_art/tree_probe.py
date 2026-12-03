"""LR-185: a probe of trees assembled from parts (raw4/parts_<kind>.png: a row of trunks, a row of boughs,
a row of foliage clumps). Every tree is a seed: a trunk, boughs behind it, clumps laid over the crown from the
back (darker, smaller) to the front (lighter). Writes out4/probe_<kind>.png for the look to be approved; the
window is to assemble the same way once the look is agreed.
"""
import os
import random
import sys

import numpy as np
from PIL import Image, ImageEnhance

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from slice import PX, quant  # noqa: E402
from slice2 import grid_things  # noqa: E402

SCALE = 0.30   # raw px -> art px at 32 px a metre (a trunk about 2.2 m)


def parts(kind):
    names = [f"trunk{k}" for k in range(4)] + [f"bough{k}" for k in range(4)] + [f"clump{k}" for k in range(4)]
    out = {}
    for name, im in grid_things(os.path.join(HERE, "raw4", f"parts_{kind}.png"), names):
        out[name] = im.resize((max(2, round(im.width * SCALE)), max(2, round(im.height * SCALE))), Image.Resampling.BOX)
    return out


def shade(im, k):
    r, g, b, a = im.split()
    rgb = ImageEnhance.Brightness(Image.merge("RGB", (r, g, b))).enhance(k)
    return Image.merge("RGBA", (*rgb.split(), a))


def tree(P, seed, size=1.0):
    rnd = random.Random(seed)
    W, H = 260, 250
    canvas = Image.new("RGBA", (W, H), (0, 0, 0, 0))
    trunk = P[f"trunk{rnd.randrange(4)}"]
    if rnd.random() < 0.5:
        trunk = trunk.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    tk = size * rnd.uniform(0.85, 1.15)
    trunk = trunk.resize((max(2, round(trunk.width * tk)), max(2, round(trunk.height * tk * rnd.uniform(0.95, 1.25)))), Image.Resampling.NEAREST)
    bx, by = W // 2, H - 4
    top = by - trunk.height
    def clump(which, k, light):
        c = P[f"clump{which}"]
        if rnd.random() < 0.5:
            c = c.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        c = c.resize((max(2, round(c.width * k)), max(2, round(c.height * k))), Image.Resampling.NEAREST)
        return shade(c, light)

    def put(c, x, y):
        canvas.alpha_composite(c, (int(max(0, min(W - c.width, x - c.width / 2))), int(max(0, min(H - c.height, y - c.height / 2)))))

    # boughs behind the trunk, from its upper third outward; each ends in leaves
    tips = []
    for k in range(rnd.randint(0, 2)):
        b = P[f"bough{rnd.randrange(4)}"]
        left = k == 0 if rnd.random() < 0.5 else k != 0
        al = np.array(b)[..., 3] > 0
        thick_right = al[:, al.shape[1] // 2:].sum() > al[:, : al.shape[1] // 2].sum()
        if thick_right != left:   # the thick end goes to the trunk
            b = b.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        bk = tk * rnd.uniform(0.5, 0.7)
        b = shade(b.resize((round(b.width * bk), round(b.height * bk)), Image.Resampling.NEAREST), 0.85)
        y = top + round(trunk.height * rnd.uniform(0.12, 0.3)) - b.height // 2
        x = bx - b.width + 5 if left else bx - 5
        canvas.alpha_composite(b, (max(0, x), max(0, y)))
        tips.append((x + (b.width * 0.2 if left else b.width * 0.8), y + b.height * 0.35))
    canvas.alpha_composite(trunk, (bx - trunk.width // 2, top))
    # the crown: one large mass over the trunk's top, lesser clumps round its rim (they overlap it,
    # the upper ones behind and darker, the lower in front and lighter), a small one on each bough's tip
    mk = tk * rnd.uniform(0.95, 1.25)
    main = clump(0, mk, 0.92)
    cx, cy = bx + rnd.uniform(-5, 5), top + trunk.height * 0.18 - main.height * 0.22
    n = rnd.randint(3, 6)
    rim = []
    for k in range(n):
        ang = 6.2832 * (k + rnd.uniform(-0.3, 0.3)) / n
        rim.append((cy + np.sin(ang) * main.height * rnd.uniform(0.22, 0.38), cx + np.cos(ang) * main.width * rnd.uniform(0.28, 0.42)))
    rim.sort()
    back = [r for r in rim if r[0] < cy]
    front = [r for r in rim if r[0] >= cy]
    for y, x in back:
        put(clump(rnd.choice([1, 1, 2]), tk * rnd.uniform(0.7, 0.95), 0.78), x, y)
    put(main, cx, cy)
    for x, y in tips:
        put(clump(rnd.choice([2, 3]), tk * rnd.uniform(0.6, 0.85), 0.9), x, y)
    for i, (y, x) in enumerate(front):
        put(clump(rnd.choice([1, 2, 2, 3]), tk * rnd.uniform(0.6, 0.9), 0.98 + 0.08 * i / max(1, len(front))), x, y)
    box = canvas.getbbox()
    return quant(canvas.crop(box), 32)


def main():
    kind = sys.argv[1] if len(sys.argv) > 1 else "oak"
    P = parts(kind)
    os.makedirs(os.path.join(HERE, "out4"), exist_ok=True)
    trees = [tree(P, 100 + k, size=[1.0, 1.0, 0.8, 1.15][k % 4]) for k in range(12)]
    cols, cw, chh, Z = 6, 200, 215, 3
    sheet = Image.new("RGB", (cols * cw * Z // 2, 2 * chh * Z // 2), (79, 147, 52))
    for k, t in enumerate(trees):
        t2 = t.resize((t.width * Z // 2, t.height * Z // 2), Image.Resampling.NEAREST)
        x = (k % cols) * cw * Z // 2 + (cw * Z // 2 - t2.width) // 2
        y = (k // cols + 1) * chh * Z // 2 - t2.height - 8
        sheet.paste(t2, (x, y), t2)
    sheet.save(os.path.join(HERE, "out4", f"probe_{kind}.png"))
    print("probe", kind, sheet.size, len(P))


if __name__ == "__main__":
    main()
