#!/usr/bin/env python3
"""LR-182: cuts the raw sheets (raw/*.png, generated with codex, magenta background) into
sprites on the game's grid (PX px per metre): keys the magenta out, finds the things as
connected blobs, scales them down and brings each to a small palette.
Out: out/<name>.png + out/index.json.   python3 tools/content_gen/vibe_art/slice.py
Needs Pillow, numpy, scipy."""
import json, os, sys
import numpy as np
from PIL import Image
from scipy import ndimage

HERE = os.path.dirname(os.path.abspath(__file__))
RAW, OUT = os.path.join(HERE, "raw"), os.path.join(HERE, "out")
PX = 32   # art pixels per metre

WALLS = ["log", "plank", "timber", "adobe", "rubble", "ashlar", "brick", "marble"]
ROOFS = ["roof_tile", "roof_shingle", "roof_thatch", "roof_slate"]
OPENINGS = ["door_plank", "door_iron", "door_arch", "door_double", "window_shutters", "window_plain", "window_arch", "window_flowers"]
OPEN_M = {"door_plank": (1.0, 2.0), "door_iron": (1.0, 2.0), "door_arch": (1.0, 2.1), "door_double": (1.6, 2.1),
          "window_shutters": (1.5, 1.1), "window_plain": (0.9, 1.0), "window_arch": (0.9, 1.2), "window_flowers": (1.0, 1.2)}
FURN_A = ["bed", "bed_double", "table", "chair", "bench", "chest", "wardrobe", "shelf", "barrel", "crate", "fireplace", "oven", "cauldron"]
FURN_B = ["workbench", "loom", "spinning_wheel", "anvil", "forge", "brazier", "amphorae", "basket", "rug", "well", "haystack", "trough"]
# a thing's width in metres (the height follows the picture)
FURN_W = {"bed": 1.0, "bed_double": 1.8, "table": 1.8, "chair": 0.7, "bench": 1.8, "chest": 1.0, "wardrobe": 1.2, "shelf": 1.2,
          "barrel": 0.8, "crate": 0.9, "fireplace": 1.6, "oven": 1.6, "cauldron": 1.4, "workbench": 1.8, "loom": 1.5,
          "spinning_wheel": 1.1, "anvil": 0.9, "forge": 1.6, "brazier": 0.8, "amphorae": 1.2, "basket": 0.7, "rug": 1.8,
          "well": 1.6, "haystack": 1.6, "trough": 1.6}


def mask_of(a):
    r, g, b = a[..., 0].astype(int), a[..., 1].astype(int), a[..., 2].astype(int)
    return ~((r > 170) & (b > 170) & (g < 110) & (abs(r - b) < 70))   # True = the thing


def quant(im, colours=28):
    """a small palette, the alpha kept hard"""
    a = np.array(im.convert("RGBA"))
    alpha = a[..., 3] >= 128
    rgb = Image.fromarray(a[..., :3]).quantize(colours, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGB")
    o = np.dstack([np.array(rgb), np.where(alpha, 255, 0).astype(np.uint8)])
    o[~alpha] = 0
    return Image.fromarray(o, "RGBA")


def cells(path, cols, rows):
    """the sheet's cells: split evenly, each trimmed to its own non-magenta box"""
    im = Image.open(path).convert("RGB")
    a = np.array(im)
    m = mask_of(a)
    H, W = m.shape
    out = []
    for r in range(rows):
        for c in range(cols):
            x0, x1, y0, y1 = c * W // cols, (c + 1) * W // cols, r * H // rows, (r + 1) * H // rows
            sub = m[y0:y1, x0:x1]
            ys, xs = np.where(sub)
            # the inner box where whole rows / columns are the thing (the separators drop out)
            rowsok = np.where(sub.mean(axis=1) > 0.85)[0]
            colsok = np.where(sub.mean(axis=0) > 0.85)[0]
            bx0, bx1, by0, by1 = colsok.min(), colsok.max() + 1, rowsok.min(), rowsok.max() + 1
            out.append(im.crop((x0 + bx0 + 2, y0 + by0 + 2, x0 + bx1 - 2, y0 + by1 - 2)))
    return out


def seamless_x(im, blend):
    """the right edge runs into the left: the last `blend` columns cross-fade to the columns before the first"""
    a = np.array(im.convert("RGB")).astype(float)
    w = a.shape[1]
    core = a[:, : w - blend].copy()
    for k in range(blend):
        t = (k + 1) / (blend + 1)
        core[:, k] = a[:, w - blend + k] * (1 - t) + a[:, k] * t
    return Image.fromarray(core.astype(np.uint8), "RGB")


def blobs(path, names, min_area=2500):
    im = Image.open(path).convert("RGB")
    a = np.array(im)
    m = mask_of(a)
    m = ndimage.binary_opening(m, iterations=1)
    lab, n = ndimage.label(ndimage.binary_dilation(m, iterations=6))
    boxes = []
    for sl in ndimage.find_objects(lab):
        if sl is None:
            continue
        sub = m[sl]
        if sub.sum() < min_area:
            continue
        ys, xs = np.where(sub)
        boxes.append((sl[1].start + xs.min(), sl[0].start + ys.min(), sl[1].start + xs.max() + 1, sl[0].start + ys.max() + 1))
    # reading order: rows by the box's middle, then left to right
    boxes.sort(key=lambda b: (b[1] + b[3]) / 2)
    rows, cur = [], []
    for b in boxes:
        if cur and (b[1] + b[3]) / 2 > max(c[3] for c in cur) - 0.25 * (cur[0][3] - cur[0][1]):
            rows.append(cur)
            cur = []
        cur.append(b)
    if cur:
        rows.append(cur)
    ordered = [b for row in rows for b in sorted(row, key=lambda b: b[0])]
    if len(ordered) != len(names):
        print(f"  {os.path.basename(path)}: {len(ordered)} things for {len(names)} names", file=sys.stderr)
    out = []
    for b, name in zip(ordered, names):
        rgb = a[b[1]:b[3], b[0]:b[2]]
        al = (m[b[1]:b[3], b[0]:b[2]] * 255).astype(np.uint8)
        out.append((name, Image.fromarray(np.dstack([rgb, al]), "RGBA")))
    return out


def fit(im, w, h=None):
    if h is None:
        h = max(1, round(im.height * w / im.width))
    return im.resize((w, h), Image.Resampling.BOX)


def main():
    os.makedirs(OUT, exist_ok=True)
    index = {"px_per_m": PX, "walls": {}, "roofs": {}, "openings": {}, "furniture": {}}
    for name, c in zip(WALLS, cells(os.path.join(RAW, "walls_sheet.png"), 4, 2)):
        t = fit(c, PX * 2 + 8, PX * 2)          # 2 m x 2 m and a strip to blend the seam
        t = quant(seamless_x(t, 8).convert("RGBA"), 24)
        t.save(os.path.join(OUT, name + ".png"))
        index["walls"][name] = {"w_m": 2, "h_m": 2}
    for name, c in zip(ROOFS, cells(os.path.join(RAW, "roofs_sheet.png"), 4, 1)):
        t = fit(c, PX * 2 + 8, PX * 2)
        t = quant(seamless_x(t, 8).convert("RGBA"), 24)
        t.save(os.path.join(OUT, name + ".png"))
        index["roofs"][name] = {"w_m": 2, "h_m": 2}
    for name, im in blobs(os.path.join(RAW, "openings_sheet.png"), OPENINGS):
        wm, hm = OPEN_M[name]
        t = quant(fit(im, round(wm * PX), round(hm * PX)), 28)
        t.save(os.path.join(OUT, name + ".png"))
        index["openings"][name] = {"w_m": wm, "h_m": hm}
    for sheet, names in (("furniture_a.png", FURN_A), ("furniture_b.png", FURN_B)):
        for name, im in blobs(os.path.join(RAW, sheet), names):
            t = quant(fit(im, round(FURN_W[name] * PX)), 28)
            t.save(os.path.join(OUT, name + ".png"))
            index["furniture"][name] = {"w_m": FURN_W[name], "px": [t.width, t.height]}
    with open(os.path.join(OUT, "index.json"), "w", encoding="utf-8") as f:
        json.dump(index, f, ensure_ascii=False, indent=1)
    print("sprites:", sum(len(v) for v in index.values() if isinstance(v, dict)))


if __name__ == "__main__":
    main()
