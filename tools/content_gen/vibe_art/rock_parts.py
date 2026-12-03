#!/usr/bin/env python3
"""LR-185: stand-in rocks drawn by code (32 px a metre) by where they lie, till codex draws raw4/rocks_*:
  flat   rounded boulders sunk in the turf, moss or lichen on the crown
  foot   angular blocks fallen from above (talus), sharp facets, piled
  slope  slabs tilted with the slope: a low front, the top face toward the sky, the foot buried
  cliff  tall shards of an outcrop with strata running across
  snow   boulders under a cap of snow
Every rock is a faceted mass: an outline of random radii, facets round points inside, each facet lit
flat by its own normal (the low-poly vibe), a dark contour. The stone's colours by the belt.
Used by pack_nature.py; run alone for a contact sheet:  python3 rock_parts.py out.png"""
import math
import random
import sys

import numpy as np
from PIL import Image

LIGHT = np.array([-0.55, -0.62, 0.56])
LIGHT = LIGHT / np.linalg.norm(LIGHT)

STONE = {   # dark .. light
    "grey": ["#2c2a2a", "#4a4744", "#6a6660", "#8c877e", "#b0aa9e", "#cfc9bb"],
    "hellenic": ["#4a4238", "#706656", "#968a74", "#b9ad94", "#d6ccb2", "#ece4cc"],
    "nilotic": ["#4a3420", "#74522e", "#9a7040", "#bc9256", "#d6b070", "#ecd092"],
    "mesopotamian": ["#3c2a20", "#5e4232", "#7e5c44", "#9c785a", "#b89474", "#d0b090"],
    "forest": ["#262826", "#40443e", "#5c6058", "#7a7e74", "#9a9e92", "#bcbfb2"],
    "norse": ["#1e2024", "#363a40", "#50565c", "#6c7278", "#8a9096", "#aab0b4"],
    "steppe": ["#3a2a22", "#5c4234", "#7c5a48", "#9a7660", "#b8927a", "#d0ae96"],
}
MOSS = ["#1e3214", "#30501e", "#4a6e2a", "#6a8e3a"]
LICHEN = ["#8a8a5a", "#b0a868", "#cfc488"]
SNOW = ["#8a98ac", "#b4c0d0", "#dce4ee", "#f6f9fc"]


def hexs(cs):
    return [np.array([int(c[i:i + 2], 16) for i in (1, 3, 5)], float) for c in cs]


def mass(rnd, w, h, pal, *, jag=0.18, facets=7, round_=0.0, tilt=0.0, strata=0, flat_base=True):
    """a faceted stone w x h px: its outline from random radii round the middle (round_ smooths it), facets
    by nearest point, each facet's normal from its centre's place on a dome (tilt leans the dome toward the sky
    and the viewer: a slab), strata: lines across"""
    W, H = w + 4, h + 4
    cx, cy = W / 2, H * 0.58
    n = 14
    rad = [1 - jag * rnd.random() for _ in range(n)]
    for _ in range(int(round_ * 3)):
        rad = [(rad[i - 1] + 2 * rad[i] + rad[(i + 1) % n]) / 4 for i in range(n)]
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    ang = np.arctan2((yy - cy) / (h * 0.58), (xx - cx) / (w / 2))
    dist = np.hypot((xx - cx) / (w / 2), (yy - cy) / (h * 0.58))
    t = (ang + math.pi) / (2 * math.pi) * n
    i0 = np.floor(t).astype(int) % n
    f = t - np.floor(t)
    r = np.array(rad)[i0] * (1 - f) + np.array(rad)[(i0 + 1) % n] * f
    alpha = dist <= r
    if flat_base:   # stands on the ground: a flatter, wider foot
        alpha &= yy <= cy + h * 0.42
    # facets: Voronoi round points spread over the mass
    pts = [(cx + rnd.uniform(-0.45, 0.45) * w, cy + rnd.uniform(-0.5, 0.35) * h) for _ in range(facets)]
    d = np.stack([np.hypot(xx - px, yy - py) for px, py in pts])
    fid = np.argmin(d, axis=0)
    rgb = np.zeros((H, W, 3))
    P = hexs(pal)
    for k, (px, py) in enumerate(pts):
        nx = (px - cx) / (w / 2) * 0.9 + rnd.uniform(-0.25, 0.25)
        ny = (py - cy) / (h / 2) * 0.9 + rnd.uniform(-0.25, 0.25) - tilt
        nz = math.sqrt(max(0.05, 1 - min(0.95, nx * nx + ny * ny)))
        nn = math.sqrt(nx * nx + ny * ny + nz * nz)
        sh = (nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2]) / nn
        tone = np.clip((sh + 0.25) / 1.2 + rnd.uniform(-0.05, 0.05), 0, 0.999)
        m = (fid == k) & alpha
        rgb[m] = P[int(tone * len(P))]
    # facet edges: a lighter or darker seam where two facets meet
    edge = (fid != np.roll(fid, 1, 1)) | (fid != np.roll(fid, 1, 0))
    rgb[edge & alpha] *= 0.82
    if strata:
        for k in range(strata):
            y0 = rnd.uniform(0.15, 0.85) * H
            sl = rnd.uniform(-0.18, 0.18)
            m = (np.abs(yy - (y0 + sl * (xx - cx))) < 0.7) & alpha
            rgb[m] *= 0.62
            m2 = (np.abs(yy - (y0 + 1 + sl * (xx - cx))) < 0.5) & alpha
            rgb[m2] *= 1.12
    # grain: a few pits and glints
    for _ in range(int(w * h / 30)):
        x, y = int(rnd.uniform(0, W)), int(rnd.uniform(0, H))
        if alpha[y, x]:
            rgb[y, x] *= rnd.choice((0.8, 0.88, 1.1))
    # foot in its own shade
    rgb[alpha & (yy > cy + h * 0.3)] *= 0.86
    # contour
    m = alpha
    contour = m & ~(np.roll(m, 1, 0) & np.roll(m, -1, 0) & np.roll(m, 1, 1) & np.roll(m, -1, 1))
    rgb[contour] = P[0] * 0.8
    return rgb, alpha, yy, cy


def cover(rnd, rgb, alpha, yy, cy, h, pal, share, top=0.45):
    """moss, lichen or snow on what faces the sky: a cap over the crown, its lower edge ragged but smooth,
    thicker in the middle and on the sunny side, lit at its top"""
    P = hexs(pal)
    H, W = alpha.shape
    walk, v = [], 0.0
    for x in range(W):
        v = v * 0.75 + rnd.uniform(-1.0, 1.0)
        walk.append(v)
    xs = [x for x in range(W) if alpha[:, x].any()]
    if not xs:
        return rgb
    x0, x1 = xs[0], xs[-1]
    for x in xs:
        col = np.nonzero(alpha[:, x])[0]
        y0 = col[0]
        u = (x - x0) / max(1, x1 - x0)
        depth = 2.2 * share * h * top * (0.35 + 0.65 * math.sin(math.pi * u)) * (1.1 - 0.25 * u) + walk[x] * 1.4
        depth = int(max(0, depth))
        for y in range(y0, min(y0 + depth + 1, H)):
            if not alpha[y, x]:
                continue
            f = (y - y0) / max(1, depth)
            k = int(np.clip((1 - f) * (len(P) - 0.01) - u * 0.9 + 0.4, 0, len(P) - 1))
            if y == y0 + depth:
                k = 0   # the cap's lower edge in shade
            rgb[y, x] = P[k]
    return rgb


def img(rgb, alpha):
    a = np.zeros(alpha.shape + (4,), np.uint8)
    a[..., :3] = np.clip(rgb, 0, 255).astype(np.uint8)
    a[..., 3] = np.where(alpha, 255, 0)
    im = Image.fromarray(a, "RGBA")
    return im.crop(im.getbbox())


def rock(place, stone, seed):
    rnd = random.Random(seed)
    pal = STONE[stone]
    if place == "flat":   # rounded, sunk, moss or lichen on the crown
        w = rnd.randint(30, 52)
        rgb, al, yy, cy = mass(rnd, w, int(w * rnd.uniform(0.55, 0.75)), pal, jag=0.12, facets=6, round_=1.0)
        if stone in ("forest", "norse", "grey") or rnd.random() < 0.3:
            rgb = cover(rnd, rgb, al, yy, cy, w * 0.6, MOSS if stone != "norse" else LICHEN, rnd.uniform(0.3, 0.6))
    elif place == "foot":   # angular fallen blocks
        w = rnd.randint(22, 46)
        rgb, al, yy, cy = mass(rnd, w, int(w * rnd.uniform(0.7, 1.0)), pal, jag=0.32, facets=5)
    elif place == "slope":   # a slab leaning with the slope: low front, a big sky face
        w = rnd.randint(34, 58)
        rgb, al, yy, cy = mass(rnd, w, int(w * rnd.uniform(0.45, 0.6)), pal, jag=0.22, facets=6, tilt=0.7, strata=1)
    elif place == "cliff":   # tall shards with strata
        w = rnd.randint(26, 44)
        rgb, al, yy, cy = mass(rnd, w, int(w * rnd.uniform(1.4, 2.1)), pal, jag=0.35, facets=8, strata=3)
    else:   # snow
        w = rnd.randint(30, 50)
        rgb, al, yy, cy = mass(rnd, w, int(w * rnd.uniform(0.6, 0.85)), pal, jag=0.2, facets=6, round_=0.5)
        rgb = cover(rnd, rgb, al, yy, cy, w * 0.7, SNOW, rnd.uniform(0.5, 0.8), top=0.55)
    return img(rgb, al)


PLACES = ["flat", "foot", "slope", "cliff", "snow"]
BELTS = ["hellenic", "nilotic", "mesopotamian", "forest", "norse", "steppe"]
PER = 4


def all_rocks():
    """-> [(name, image)]: rk_<place>_<i> in grey stone, rk_flat_<belt>_<i> by the belt"""
    out = []
    for p in PLACES:
        for i in range(PER):
            out.append((f"rk_{p}_{i}", rock(p, "grey", 7000 + PLACES.index(p) * 31 + i)))
    for b in BELTS:
        for i in range(PER):
            out.append((f"rk_flat_{b}_{i}", rock("flat", b, 7500 + BELTS.index(b) * 31 + i)))
        for i in range(2):
            out.append((f"rk_foot_{b}_{i}", rock("foot", b, 7700 + BELTS.index(b) * 31 + i)))
    return out


if __name__ == "__main__":
    rocks = all_rocks()
    sheet = Image.new("RGBA", (900, 400), (94, 122, 58, 255))
    x = y = rowh = 4
    for _, t in rocks:
        if x + t.width > 896:
            x, y, rowh = 4, y + rowh + 6, 0
        sheet.paste(t, (x, y), t)
        x += t.width + 6
        rowh = max(rowh, t.height)
    sheet = sheet.crop((0, 0, 900, y + rowh + 4))
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(sys.argv[1] if len(sys.argv) > 1 else "rocks.png")
