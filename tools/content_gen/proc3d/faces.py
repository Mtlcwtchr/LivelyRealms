"""LR-246: pixel faces stamped over the pixelized head, the RimWorld way (faces are drawn, not sculpted).

Features are tiny hand-made pixel stamps (data below); scene5.py writes where the anchors land on screen
for every frame and whether they are visible (ray cast) and facing the camera.

  python faces.py gbuf_dir name dirs frames out.png
"""
import json
import sys

import numpy as np
from PIL import Image

import pixelize3 as PX

# stamps: rows of chars; '.' = keep, other chars index the palette
STAMPS = {
    "eye": ["wk", "kk", "kk"],      # 2x3 dark eye with a catch light
    "eye_side": ["k", "k", "k"],    # profile: a 1x3 sliver
    "brow": [".bb", "bb."],
    "brow_side": ["bb"],
    "mouth": ["mmm"],
    "mouth_side": ["m"],
}
SKIN = (226, 168, 128)  # scene3.SKIN
PAL = {"k": (34, 22, 26), "w": (238, 230, 218), "b": (58, 34, 26), "m": (120, 54, 50)}


def stamp(out, st, x, y, flip=False):
    H, W = out.shape[:2]
    rows = STAMPS[st]
    h, w = len(rows), len(rows[0])
    x0, y0 = int(round(x - w / 2)), int(round(y - h / 2))
    for j, r in enumerate(rows):
        for i, ch in enumerate(r[::-1] if flip else r):
            yy, xx = y0 + j, x0 + i
            if ch != "." and 0 <= yy < H and 0 <= xx < W and out[yy, xx, 3] > 0:
                out[yy, xx, :3] = PAL[ch]


def light_face(out, base, fd, skin):
    """the face is lit flat (one mid tone), like a drawn head sprite: shading bands across a 30 px face
    swallow the features"""
    alb = np.array(Image.open(base + "_albedo.png").convert("RGB")).astype(int)
    isskin = np.abs(alb - np.array(skin, int)).sum(2) < 40
    pts = [fd[k] for k in ("eye_l", "eye_r", "mouth") if fd[k]["seen"]]
    if not pts:
        return
    cx = sum(p["x"] for p in pts) / len(pts); cy = sum(p["y"] for p in pts) / len(pts)
    H, W = out.shape[:2]
    yy, xx = np.mgrid[0:H, 0:W]
    inside = ((xx - cx) / (10.5 * W / 128)) ** 2 + ((yy - cy) / (9.0 * W / 128)) ** 2 <= 1
    sel = inside & isskin & (out[..., 3] > 0)
    rp = PX.ramp_of(skin)
    lum = out[..., :3].astype(int).sum(2)
    out[sel & (lum < int(rp[2].astype(int).sum())), :3] = rp[2]


def face(out, fd):
    side = abs(fd["turn"]) > 0.6           # profile view
    if fd["toward"] < -0.2:                # looking away: back of the head
        return out
    for k in ("brow_l", "brow_r", "eye_l", "eye_r", "mouth"):
        a = fd[k]
        if not a["seen"] or a["facing"] < 0.15:
            continue
        kind = k.split("_")[0]
        st = kind + ("_side" if side else "")
        flip = k.endswith("_r") if not side else fd["turn"] < 0
        stamp(out, st, a["x"], a["y"], flip=flip)
    return out


def sheet(gdir, name, dirs, frames):
    tiles = []
    for d in dirs:
        row = []
        for f in range(frames):
            base = f"{gdir}/{name}_{d}_{f}"
            t = PX.pixelize(base)
            try:
                fd = json.load(open(base + "_face.json"))
                light_face(t, base, fd, tuple(fd.get("skin", SKIN)))
                t = face(t, fd)
            except FileNotFoundError:
                pass
            row.append(t)
        tiles.append(row)
    F = tiles[0][0].shape[0]
    out = np.zeros((len(dirs) * F, frames * F, 4), np.uint8)
    for r, row in enumerate(tiles):
        for c, t in enumerate(row):
            out[r * F:(r + 1) * F, c * F:(c + 1) * F] = t
    return out


if __name__ == "__main__":
    g, name, dirs, frames, dst = sys.argv[1:6]
    Image.fromarray(sheet(g, name, dirs, int(frames)), "RGBA").save(dst)
