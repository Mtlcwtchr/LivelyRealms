#!/usr/bin/env python3
"""LR-182: the belts' sheets (raw2/<belt>_build.png, <belt>_furniture.png) cut to the game's
grid, as slice.py does. Out: out2/<belt>/<name>.png + out2/index.json and out2/_mock.png.
python3 tools/content_gen/vibe_art/slice2.py"""
import json, os, sys
import numpy as np
from PIL import Image, ImageDraw
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from slice import PX, mask_of, quant, seamless_x, fit, blobs  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
RAW, OUT = os.path.join(HERE, "raw2"), os.path.join(HERE, "out2")
BELTS = ["hellenic", "nilotic", "mesopotamian", "forest", "norse", "steppe"]
BUILD = ["wall_a", "wall_b", "wall_c", "floor", "roof_a", "roof_b", "door", "window"]
FURN_SCALE = 0.19   # raw px -> art px (a bed about a metre wide)


def build_cells(path):
    im = Image.open(path).convert("RGB")
    a = np.array(im)
    m = mask_of(a)
    H, W = m.shape
    out = []
    for k in range(8):
        r, c = divmod(k, 4)
        x0, x1, y0, y1 = c * W // 4, (c + 1) * W // 4, r * H // 2, (r + 1) * H // 2
        sub = m[y0:y1, x0:x1]
        if k < 6:
            rowsok = np.where(sub.mean(axis=1) > 0.85)[0]
            colsok = np.where(sub.mean(axis=0) > 0.85)[0]
            out.append(im.crop((x0 + colsok.min() + 3, y0 + rowsok.min() + 3, x0 + colsok.max() - 2, y0 + rowsok.max() - 2)))
        else:   # a door / a window on the magenta: the thing's box, the frame lines at the cell's edge dropped
            inner = sub[8:-8, 8:-8]
            ys, xs = np.where(inner)
            bx0, bx1, by0, by1 = xs.min() + 8, xs.max() + 9, ys.min() + 8, ys.max() + 9
            rgb = a[y0 + by0:y0 + by1, x0 + bx0:x0 + bx1]
            al = (sub[by0:by1, bx0:bx1] * 255).astype(np.uint8)
            out.append(Image.fromarray(np.dstack([rgb, al]), "RGBA"))
    return out


def grid_things(path, names, cols=4, rows=3):
    """the things of a sheet by the grid's cells: all that is drawn in a cell is one thing (a thing in pieces stays whole)"""
    from scipy import ndimage
    im = Image.open(path).convert("RGB")
    a = np.array(im)
    m = ndimage.binary_opening(mask_of(a), iterations=1)
    lab, n = ndimage.label(ndimage.binary_dilation(m, iterations=6))
    H, W = m.shape
    boxes = {}
    for k, sl in enumerate(ndimage.find_objects(lab)):
        if sl is None:
            continue
        sub = m[sl] & (lab[sl] == k + 1)
        if sub.sum() < 150:
            continue
        ys, xs = np.where(sub)
        b = (sl[1].start + xs.min(), sl[0].start + ys.min(), sl[1].start + xs.max() + 1, sl[0].start + ys.max() + 1)
        cell = (min(rows - 1, int((b[1] + b[3]) / 2 * rows / H)), min(cols - 1, int((b[0] + b[2]) / 2 * cols / W)))
        o = boxes.get(cell)
        boxes[cell] = b if o is None else (min(o[0], b[0]), min(o[1], b[1]), max(o[2], b[2]), max(o[3], b[3]))
    out = []
    for i, name in enumerate(names):
        b = boxes.get(divmod(i, cols))
        if b is None:
            continue
        al = (m[b[1]:b[3], b[0]:b[2]] * 255).astype(np.uint8)
        out.append((name, Image.fromarray(np.dstack([a[b[1]:b[3], b[0]:b[2]], al]), "RGBA")))
    return out


def main():
    index = {"px_per_m": PX, "belts": {}}
    for belt in BELTS:
        d = os.path.join(OUT, belt)
        os.makedirs(d, exist_ok=True)
        ent = {"build": {}, "furniture": {}}
        for name, c in zip(BUILD, build_cells(os.path.join(RAW, belt + "_build.png"))):
            if name in ("door", "window"):
                hm = 2.1 if name == "door" else 1.0
                t = quant(fit(c, max(1, round(c.width * hm * PX / c.height)), round(hm * PX)), 28)
            elif name.startswith("wall"):
                t = quant(seamless_x(fit(c, PX * 2 + 8, PX * 2), 8).convert("RGBA"), 28)
            else:   # LR-184: floors and roofs repeat both ways
                t = seamless_x(fit(c, PX * 2 + 8, PX * 2 + 8), 8)
                t = seamless_x(t.transpose(Image.Transpose.ROTATE_90), 8).transpose(Image.Transpose.ROTATE_270)
                t = quant(t.convert("RGBA"), 28)
            t.save(os.path.join(d, name + ".png"))
            ent["build"][name] = [t.width, t.height]
        names = [f"f{k:02d}" for k in range(12)]
        for name, im in blobs(os.path.join(RAW, belt + "_furniture.png"), names, min_area=1500):
            t = quant(fit(im, max(4, round(im.width * FURN_SCALE))), 28)
            t.save(os.path.join(d, name + ".png"))
            ent["furniture"][name] = [t.width, t.height]
        for view in ("back", "side"):   # LR-185: the same things from behind and from the side (their front to the east)
            vp = os.path.join(RAW, f"{belt}_furniture_{view}.png")
            if not os.path.exists(vp):
                continue
            for name, im in grid_things(vp, names):
                t = quant(fit(im, max(4, round(im.width * FURN_SCALE))), 28)
                t.save(os.path.join(d, f"{name}_{view}.png"))
        index["belts"][belt] = ent
    with open(os.path.join(OUT, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, ensure_ascii=False, indent=1)
    # the mock: per belt three fronts (each wall with a roof, the door and the window), then the floor with the things
    L = lambda b, n: Image.open(os.path.join(OUT, b, n + ".png")).convert("RGBA")
    rowH = 250
    Wm = 3 * 216 + 16 + 760
    im = Image.new("RGBA", (Wm, rowH * len(BELTS) + 10), (58, 66, 52, 255))
    for bi, b in enumerate(BELTS):
        y = 10 + bi * rowH
        for k, w in enumerate(("wall_a", "wall_b", "wall_c")):
            fx = 12 + k * 216
            wt, rt = L(b, w), L(b, "roof_a" if k != 1 else "roof_b")
            for i in range(3):
                im.alpha_composite(rt, (fx + i * 64, y))
                im.alpha_composite(rt.crop((0, 0, 64, 40)), (fx + i * 64, y + 64))
                im.alpha_composite(wt, (fx + i * 64, y + 104))
                im.alpha_composite(wt.crop((0, 0, 64, 32)), (fx + i * 64, y + 168))
            ImageDraw.Draw(im).rectangle((fx, y + 102, fx + 191, y + 105), fill=(36, 24, 16, 255))
            dd, ww = L(b, "door"), L(b, "window")
            im.alpha_composite(dd, (fx + 24, y + 200 - dd.height))
            im.alpha_composite(ww, (fx + 116, y + 200 - 30 - ww.height))
        fx0 = 12 + 3 * 216 + 8
        fl = L(b, "floor")
        for i in range(fx0, Wm - 8, 64):
            for j in range(0, 200, 64):
                im.alpha_composite(fl.crop((0, 0, min(64, Wm - 8 - i), min(64, 200 - j))), (i, y + j))
        x, yy, rh = fx0 + 8, y + 8, 0
        for n in sorted(index["belts"][b]["furniture"]):
            s = L(b, n)
            if x + s.width > Wm - 12:
                x, yy, rh = fx0 + 8, yy + rh + 6, 0
            if yy + s.height > y + 200:
                break
            im.alpha_composite(s, (x, yy))
            x += s.width + 8
            rh = max(rh, s.height)
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).convert("RGB").save(os.path.join(OUT, "_mock.png"))
    print("mock", im.size)


if __name__ == "__main__":
    main()
