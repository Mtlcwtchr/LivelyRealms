"""LR-246: comparison sheet for characters and animals, codex vs procedural (approval only).
  python pilot_sheet_living.py <garments_dir> <animals_dir> out.png
"""
import os
import sys

from PIL import Image, ImageDraw

from pilot_sheet import font

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
LPC = os.path.join(ROOT, "assets_local", "lpc")
AN = os.path.join(ROOT, "content", "sprites_2d", "animals2d")


def comp(layers):
    im = Image.new("RGBA", (576, 256))
    for f in layers:
        if os.path.exists(f):
            im.alpha_composite(Image.open(f).convert("RGBA"))
    return im


def strip(sheet, F, rows, cols, gap=4):
    out = Image.new("RGBA", (len(cols) * (F + gap), len(rows) * F))
    for j, r in enumerate(rows):
        for i, c in enumerate(cols):
            out.alpha_composite(sheet.crop((c * F, r * F, (c + 1) * F, (r + 1) * F)), (i * (F + gap), j * F))
    return out


def main(gdir, adir, dst):
    S = 3
    blocks = []
    for s, sex in (("m", "male"), ("f", "female")):
        body = [f"{LPC}/body/bodies/{sex}/walk.png", f"{LPC}/head/heads/human/{sex}/walk.png",
                f"{LPC}/feet/sandals/{'male' if s == 'm' else 'thin'}/walk.png"]
        cx = comp(body + [f"{LPC}/gen/gen_south_chiton_{s}_b{i}/walk.png" for i in range(3)])
        pr = comp(body + [f"{gdir}/south_chiton_{s}_walk.png"])
        blocks.append((f"хитон ({'муж' if s == 'm' else 'жен'})", strip(cx, 64, [2, 3, 1], [0, 1, 2, 3]), strip(pr, 64, [2, 3, 1], [0, 1, 2, 3])))
    for n in ("goat", "wolf", "cattle", "deer", "horse", "bear"):
        c = Image.open(f"{AN}/{n}.png").convert("RGBA"); p = Image.open(f"{adir}/{n}.png").convert("RGBA")
        F = c.height // 4
        blocks.append((n, strip(c, F, [3, 2], [0, 1, 3, 5]), strip(p, F, [3, 2], [0, 1, 3, 5])))
    colw = max(b[1].width for b in blocks) * S
    H = 90 + sum(b[1].height * S + 44 for b in blocks)
    W = Image.new("RGB", (colw * 2 + 60, H), (52, 50, 60))
    d = ImageDraw.Draw(W)
    d.text((20, 16), "LR-246: слева codex (нейросеть), справа процедурный генератор (код, зерно)", fill=(235, 225, 200), font=font(30))
    y = 80
    for name, a, b in blocks:
        d.text((20, y), name, fill=(200, 190, 170), font=font(22))
        for k, im in enumerate((a, b)):
            im = im.resize((im.width * S, im.height * S), Image.NEAREST)
            W.paste(im, (20 + k * (colw + 20), y + 30), im)
        y += a.height * S + 44
    W.save(dst)


if __name__ == "__main__":
    main(*sys.argv[1:4])
