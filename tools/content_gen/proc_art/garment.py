"""LR-246: procedural garments on LPC bodies (no image model).

Silhouette = union of LPC cut masks (sleeveless top + skirt, CC-BY-SA/GPL LPC, same as the body).
Paint = procedural: per-frame fold height field (vertical pleats on the skirt, diagonal drape on the
torso from the left shoulder), Lambert light, hue-shifted linen ramp, belt at the waist row,
woven hem band (meander/stripe) and a coloured outline. Deterministic.
"""
import json
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from materials import PATTERNS  # noqa: E402
from pa import lambert, normals, outline, quantize, ramp_from  # noqa: E402

LPC = os.path.normpath(os.path.join(HERE, "..", "..", "..", "assets_local", "lpc"))
F = 64


def alpha(rel):
    p = os.path.join(LPC, rel)
    if not os.path.exists(p):  # some LPC parts are stored as <part>/<anim>/gray.png
        d, a = os.path.split(p); p = os.path.join(d, a[:-4], "gray.png")
    return np.array(Image.open(p).convert("RGBA"))[..., 3] > 0 if os.path.exists(p) else None


def garment(g, pals, anim="walk"):
    masks = [alpha(f"{m}/{anim}.png") for m in g["masks"]]
    m = np.zeros_like(masks[0])
    for k in masks:
        m |= k
    H, W = m.shape
    rows, cols = H // F, W // F
    base = ramp_from(pals[g["ramp"]] if isinstance(g["ramp"], str) else g["ramp"])
    trim = ramp_from(pals[g["trim_ramp"]] if isinstance(g["trim_ramp"], str) else g["trim_ramp"])
    belt = ramp_from(pals[g["belt_ramp"]] if isinstance(g["belt_ramp"], str) else g["belt_ramp"])
    out = np.zeros((H, W, 4), np.uint8)
    skirt = alpha(f"{g['masks'][-1]}/{anim}.png")
    for r in range(rows):
        for c in range(cols):
            sl = (slice(r * F, (r + 1) * F), slice(c * F, (c + 1) * F))
            fm = m[sl]
            if not fm.any():
                continue
            sk = skirt[sl]
            ys, xs = np.where(fm)
            x0, x1 = xs.min(), xs.max(); y0, y1 = ys.min(), ys.max()
            yy, xx = np.mgrid[0:F, 0:F].astype(float)
            cx = (x0 + x1) / 2
            # folds: skirt pleats every 'pleat' px (phase shifts with the walk frame), torso drape diagonal
            ph = c * 0.9
            pleat = g.get("pleat", 3.0)
            hs = np.cos((xx - cx) / pleat * np.pi + ph) * g.get("pleat_depth", 0.45) * np.clip((yy - y0) / max(1, (y1 - y0)), 0.3, 1)
            dr = np.cos(((xx - x0) + (yy - y0) * 1.2) / 4.0 * np.pi) * g.get("drape", 0.25)
            sky = sk & fm
            hgt = np.where(sky, hs, dr)
            # roundness of the body: darker to the sides
            span = max(1, (x1 - x0) / 2)
            hgt = hgt + np.sqrt(np.clip(1 - ((xx - cx) / (span + 1)) ** 2, 0, 1)) * 2.2
            sh = lambert(normals(hgt, 1.0, wrap=False), 0.3)
            v = sh * 0.9
            img = np.zeros((F, F, 4), np.uint8)
            q = quantize(v, base, 0.0)
            img[fm, :3] = q[fm]; img[fm, 3] = 255
            # belt: first skirt row(s)
            if sky.any():
                sy = np.where(sky.any(1))[0].min()
                bm = fm & (yy >= sy) & (yy < sy + g.get("belt_h", 1))
                img[bm, :3] = belt[2]
                # hem band: last rows of the skirt
                hy = np.where(sky.any(1))[0].max()
                hb = sky & (yy > hy - g.get("hem_h", 2))
                pm = PATTERNS.get(g.get("hem", "stripe"))
                if pm is not None:
                    pat = pm(F, max(2, g.get("hem_h", 2)), g.get("hem_unit", 5))
                    for (py, px) in zip(*np.where(hb)):
                        on = pat[int(py - (hy - g.get("hem_h", 2) + 1)) % pat.shape[0], int(px) % pat.shape[1]]
                        img[py, px, :3] = trim[1 if on else 3]
                else:
                    img[hb, :3] = trim[3]
            a = img[..., 3] > 0
            p = np.pad(a, 1)
            edge = a & ~(p[:-2, 1:-1] & p[2:, 1:-1] & p[1:-1, :-2] & p[1:-1, 2:])
            img[edge, :3] = base[0]  # LPC style: outline inside the silhouette
            out[sl] = img
    return out


def main(out_dir):
    pals = json.load(open(os.path.join(HERE, "recipes", "palettes.json"), encoding="utf-8"))
    rec = json.load(open(os.path.join(HERE, "recipes", "garments.json"), encoding="utf-8"))["garments"]
    os.makedirs(out_dir, exist_ok=True)
    for n, g in rec.items():
        Image.fromarray(garment(g, pals), "RGBA").save(os.path.join(out_dir, n + "_walk.png"))


if __name__ == "__main__":
    main(sys.argv[1])
