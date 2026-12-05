#!/usr/bin/env python3
"""LR-203: the rooms' floors in content/sprites_2d/build_mats.png are plain and seamless, and the campfire and
the drying rack have their pictures in furniture2d (not the old 16 px icons).

  python3 tools/content_gen/vibe_art/floors_check.py [build_mats.json]

Numbers, no eyes:
  * size     a floor is square, a whole number of metres (px_per_m) and at least 4 m (the repeat is not seen at once)
  * seam     the jump across the wrap (last column -> first, last row -> first) is no bigger than 1.5x the 90th
             percentile of the jumps between neighbouring columns / rows inside: the floor tiles without a line
  * decor    no lone thing drawn in it: the brightness averaged over every 0.5 m window (wrapping) stays within
             0.13 of the floor's mean (a hearth drawn in the planks is a darker blob than that)
Exit code 1 on any failure.
"""
import json
import os
import sys

import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", ".."))
SPR = os.path.join(ROOT, "content", "sprites_2d")
SEAM_MAX = 1.5
BLOB_MAX = 0.13
MIN_M = int(os.environ.get("FLOORS_MIN_M", 4))


def luma(a):
    return (0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]) / 255.0


def seam_ratio(L):
    """the wrap's jump (mean over the line) over the 90th percentile of the inner jumps between neighbouring
    lines, the worse of the two axes (a plank's edge inside is a jump too: the wrap may be one, not more)"""
    worst = 0.0
    for ax in (0, 1):
        d = np.percentile(np.abs(np.diff(L, axis=ax)).mean(axis=1 - ax), 90)
        wrap = np.abs(np.take(L, 0, axis=ax) - np.take(L, -1, axis=ax)).mean()
        worst = max(worst, wrap / max(d, 1e-6))
    return worst


def blob(L, win):
    """the largest deviation of a win x win (wrapping) window's mean brightness from the whole mean"""
    c = np.cumsum(np.cumsum(np.pad(L, ((0, win), (0, win)), mode="wrap"), axis=0), axis=1)
    c = np.pad(c, ((1, 0), (1, 0)))
    n = L.shape[0]
    s = c[win:win + n, win:win + n] - c[:n, win:win + n] - c[win:win + n, :n] + c[:n, :n]
    return float(np.abs(s / (win * win) - L.mean()).max())


def check_floor(name, a, ppm):
    errs = []
    h, w = a.shape[:2]
    if w != h or w % ppm or w < MIN_M * ppm:
        errs.append(f"{name}: {w}x{h} px, a square of whole metres of at least {MIN_M} m is wanted ({ppm} px/m)")
        return errs, {}
    if a.shape[2] == 4 and (a[..., 3] < 255).any():
        errs.append(f"{name}: has see-through pixels")
    L = luma(a.astype(float))
    sr, bl = seam_ratio(L), blob(L, ppm // 2)
    if sr > SEAM_MAX:
        errs.append(f"{name}: the seam at the wrap is {sr:.2f}x the inner jumps (> {SEAM_MAX})")
    if bl > BLOB_MAX:
        errs.append(f"{name}: a 0.5 m patch differs from the floor by {bl:.2f} in brightness (> {BLOB_MAX}): decor drawn in it")
    return errs, {"seam": round(sr, 2), "blob": round(bl, 3), "m": w // ppm}


def main():
    jp = sys.argv[1] if len(sys.argv) > 1 else os.path.join(SPR, "build_mats.json")
    d = json.load(open(jp, encoding="utf-8"))
    im = np.array(Image.open(os.path.join(os.path.dirname(jp), d.get("image", "build_mats.png"))).convert("RGBA"))
    ppm = int(d.get("px_per_m", 32))
    errs = []
    for s, ent in d.get("sets", {}).items():
        f = ent.get("floor")
        r = d["sprites"].get(f) if f else None
        if not r:
            errs.append(f"set {s}: no floor sprite")
            continue
        a = im[r["y"]:r["y"] + r["h"], r["x"]:r["x"] + r["w"]]
        e, info = check_floor(f, a, ppm)
        errs += e
        print(f"{f}: {({k: float(v) for k, v in info.items()})}")
    fj = os.path.join(SPR, "furniture2d.json")
    if os.path.exists(fj) and os.path.basename(jp) == "build_mats.json":
        fd = json.load(open(fj, encoding="utf-8"))
        for t in ("campfire", "drying_rack"):
            pic = fd.get("things", {}).get(t, {}).get("default")
            if not pic or pic not in fd.get("sprites", {}):
                errs.append(f"furniture2d: {t} has no picture of its own (drawn with the old icon)")
    for e in errs:
        print("ERR", e)
    print("floors:", "OK" if not errs else f"{len(errs)} errors")
    return 1 if errs else 0


if __name__ == "__main__":
    sys.exit(main())
