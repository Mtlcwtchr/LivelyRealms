"""LR-246: tileable building/ground materials (2x2 m at 32 px/m = 64x64 by default).

Each generator returns RGBA uint8. Parameters come from recipes/*.json (data-driven).
Shared idea: build a height field + region masks procedurally, light it (pa.lambert),
add per-piece tone, then quantise each region to its own hue-shifted ramp with Bayer dither.
"""
from __future__ import annotations

import numpy as np

from pa import (fbm, jitter_grid, lambert, normals, quantize, ramp_from, rgba, rng, seed_of, value_noise, voronoi)


def _layers(h, w, layers):
    out = np.zeros((h, w, 3), np.uint8)
    for mask, v, pal, dith in layers:
        q = quantize(v, pal, dith)
        out[mask] = q[mask]
    return rgba(out)


def _bevel(d, width):
    """distance-to-edge -> 0..1 plateau with rounded shoulder."""
    t = np.clip(d / max(width, 1e-6), 0, 1)
    return np.sin(t * np.pi / 2)


# ------------------------------------------------------------- coursed blocks (ashlar, brick, mudbrick)
def blocks(p, W, H, seed):
    r = rng(seed, "blocks")
    rows = p.get("rows", 4)
    rh = H / rows
    lens = p.get("len", [12, 22])
    gap = p.get("mortar", 1)
    bev = p.get("bevel", 2.0)
    yy, xx = np.mgrid[0:H, 0:W]
    dist = np.zeros((H, W)); bid = np.zeros((H, W), int)
    k = 0
    for j in range(rows):
        y0 = int(round(j * rh)); y1 = int(round((j + 1) * rh))
        # split W into blocks of random length, then rotate the row by a random offset (keeps tiling)
        cuts = [0]
        while cuts[-1] < W:
            cuts.append(cuts[-1] + int(r.integers(lens[0], lens[1] + 1)))
        cuts[-1] = W
        if W - cuts[-2] < lens[0] * 0.6 and len(cuts) > 2:
            cuts.pop(-2)
        off = int(r.integers(0, W)) if p.get("stagger", True) else 0
        for a, b in zip(cuts[:-1], cuts[1:]):
            k += 1
            xs = (np.arange(a, b) + off) % W
            for x_rel, x in enumerate(xs):
                col = np.arange(y0, y1)
                dx = min(x_rel, b - a - 1 - x_rel)
                dy = np.minimum(col - y0, y1 - 1 - col)
                dist[col, x] = np.minimum(dx, dy) - gap + 1
                bid[col, x] = k
    mortar = dist <= 0
    rough = fbm(W, H, 4, 4, seed_of(seed, "r"), 4)
    height = np.where(mortar, -0.6, _bevel(dist, bev)) + (rough - 0.5) * p.get("rough", 0.5)
    shade = lambert(normals(height, p.get("relief", 2.2)))
    tone = r.random(k + 1)[bid] * p.get("tone_var", 0.18)
    grime = fbm(W, H, 2, 2, seed_of(seed, "g"), 3)
    v = shade * 0.85 + tone - p.get("grime", 0.12) * grime
    pal = ramp_from(p["ramp"]); mpal = ramp_from(p.get("mortar_ramp", p["ramp"]))
    mv = 0.35 + 0.25 * rough
    return _layers(H, W, [(~mortar, v, pal, 0.7), (mortar, mv, mpal, 0.6)])


# ------------------------------------------------------------- rubble / cobble / flagstones (Voronoi)
def stones(p, W, H, seed):
    r = rng(seed, "stones")
    pts = jitter_grid(W, H, p.get("nx", 5), p.get("ny", 5), p.get("jitter", 0.8), r, stagger=True)
    f1, f2, idx = voronoi(W, H, pts)
    edge = f2 - f1
    gap = p.get("gap", 1.6)
    joint = edge < gap
    height = np.where(joint, -0.5, _bevel(edge - gap, p.get("bevel", 3.0)) * (0.8 + 0.4 * r.random(len(pts))[idx]))
    height = height + (fbm(W, H, 4, 4, seed_of(seed, "r"), 4) - 0.5) * p.get("rough", 0.45)
    shade = lambert(normals(height, p.get("relief", 2.0)))
    tone = r.random(len(pts))[idx] * p.get("tone_var", 0.22)
    v = shade * 0.82 + tone
    pal = ramp_from(p["ramp"]); jpal = ramp_from(p.get("joint_ramp", p["ramp"]))
    jv = 0.3 + 0.4 * fbm(W, H, 8, 8, seed_of(seed, "j"), 2)
    return _layers(H, W, [(~joint, v, pal, 0.7), (joint, jv, jpal, 0.8)])


# ------------------------------------------------------------- plaster over masonry, flaking
def plaster(p, W, H, seed):
    under = MATERIALS[p["under"]["kind"]](p["under"], W, H, seed_of(seed, "under"))
    n = fbm(W, H, 3, 3, seed_of(seed, "flake"), 5)
    flake = n > p.get("flake", 0.62)
    lip = (n > p.get("flake", 0.62) - 0.035) & ~flake
    surf = fbm(W, H, 6, 6, seed_of(seed, "s"), 4)
    v = 0.62 + 0.28 * surf - 0.25 * lip
    v[np.roll(lip, 1, 0) & ~lip & ~flake] += 0.15  # lit top lip of the hole
    pal = ramp_from(p["ramp"])
    q = quantize(v, pal, 0.8)
    img = under.copy()
    m = ~flake
    img[m, :3] = q[m]
    if "band" in p:
        img = band(img, p["band"], seed)
    if "plinth" in p:
        pl = MATERIALS[p["plinth"]["kind"]](p["plinth"], W, H, seed_of(seed, "plinth"))
        y = int(H * (1 - p["plinth"].get("h", 0.25)))
        img[y:] = pl[y:]
        img[y - 1, :, :3] = (img[y - 1, :, :3] * 0.6).astype(np.uint8)
    return img


# ------------------------------------------------------------- horizontal logs
def logs(p, W, H, seed):
    if p.get("vertical"):
        return logs({**p, "vertical": False}, H, W, seed).transpose(1, 0, 2).copy()
    r = rng(seed, "logs")
    n = p.get("count", 4)
    rh = H / n
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    j = np.floor(yy / rh)
    t = (yy - j * rh) / rh * 2 - 1  # -1..1 across a log
    cyl = np.sqrt(np.clip(1 - t * t, 0, 1))
    bark = value_noise(W, H, 16, n * 6, seed_of(seed, "bark"))  # anisotropic: long along x
    bark2 = fbm(W, H, 8, n * 3, seed_of(seed, "bark2"), 3)
    height = cyl * rh * 0.45 + (bark - 0.5) * 1.2
    shade = lambert(normals(height, 1.0), 0.15)
    tone = r.random(n + 1)[j.astype(int)] * 0.12
    v = shade * 0.85 + tone + (bark2 - 0.5) * 0.3
    cracks = (value_noise(W, H, 10, n * 8, seed_of(seed, "cr")) > 0.8) & (np.abs(t) < 0.6)
    v[cracks] -= 0.3
    gapm = np.abs(t) > p.get("gap", 0.9)
    v[gapm] = 0.05
    moss = (fbm(W, H, 4, 8, seed_of(seed, "moss"), 4) > p.get("moss", 1.1)) & (t > 0.35)
    pal = ramp_from(p["ramp"])
    layers = [(~moss, v, pal, 0.6)]
    if "moss_ramp" in p:
        layers.append((moss, 0.2 + 0.5 * shade, ramp_from(p["moss_ramp"]), 0.8))
    return _layers(H, W, layers)


# ------------------------------------------------------------- planks (floor or vertical boards)
def planks(p, W, H, seed):
    r = rng(seed, "planks")
    n = p.get("count", 5)
    vertical = p.get("vertical", False)
    if vertical:  # generate horizontal and transpose
        img = planks({**p, "vertical": False}, H, W, seed)
        return img.transpose(1, 0, 2).copy()
    rh = H / n
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    j = np.floor(yy / rh).astype(int)
    t = (yy - j * rh) / rh
    grain = value_noise(W, H, 6, n * 10, seed_of(seed, "grain"))
    grain = np.sin((grain * 10 + t * 3) * np.pi) * 0.5 + 0.5
    off = r.integers(0, W, n + 1)
    lenv = r.integers(int(W * 0.45), W + 1, n + 1)
    xr = (xx + off[j]) % W
    seam = (xr % lenv[j]) < 1
    edge = (t * rh < 1) | seam
    height = np.where(edge, -1.0, 0.0) + (grain - 0.5) * 0.25
    shade = lambert(normals(height, 1.5))
    tone = r.random(n + 1)[j] * 0.15
    v = shade * 0.72 + tone + (grain - 0.5) * p.get("grain", 0.18)
    v[np.roll(edge, -1, 0) & ~edge] += 0.12  # lit lip under each seam
    v[edge] = 0.04
    pal = ramp_from(p["ramp"])
    img = _layers(H, W, [(np.ones((H, W), bool), v, pal, 0.25)])
    if p.get("nails"):
        for x0 in np.unique(r.integers(0, W, 3)):
            for jj in range(n):
                y = int(jj * rh + rh / 2)
                img[y, x0, :3] = pal[1]
    return img


# ------------------------------------------------------------- roof: terracotta pan+cover tiles (imbrex)
def roof_tiles(p, W, H, seed):
    r = rng(seed, "rt")
    cols = p.get("cols", 6); rows = p.get("rows", 4)
    cw = W / cols; rh = H / rows
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    j = np.floor(yy / rh); ty = (yy - j * rh) / rh
    off = (j % 2) * cw * 0.5 if p.get("stagger", False) else 0
    tx = ((xx + off) % cw) / cw * 2 - 1
    cyl = np.sqrt(np.clip(1 - tx * tx, 0, 1))
    # each course: tile rounded at the lower end, previous course casts a band of shadow at the top
    lower = np.clip((ty - 0.82) / 0.18, 0, 1)
    nose = cyl * (1 - lower ** 2) + 0.0
    height = cyl * 2.4 + ty * 2.0 - lower * 3.0
    shade = lambert(normals(height, 1.3), 0.25)
    shade = shade - np.clip(0.28 - ty, 0, 0.28) * 2.0  # shadow of the course above
    shade = shade + ((ty > 0.74) & (ty < 0.86)) * 0.18 * cyl  # sunlit rounded nose
    tid = (j * cols + np.floor(((xx + off) % W) / cw)).astype(int)
    tone = r.random(rows * cols + cols + 1)[tid] * p.get("tone_var", 0.14)
    grime = fbm(W, H, 3, 3, seed_of(seed, "g"), 3)
    v = shade * 0.9 + tone - grime * 0.1
    gapm = (np.abs(tx) > 0.93) | ((ty > 0.96) & (nose < 0.6))
    v[gapm] = 0.04
    return _layers(H, W, [(np.ones((H, W), bool), v, ramp_from(p["ramp"]), 0.6)])


# ------------------------------------------------------------- shingles (wood) / slate
def shingles(p, W, H, seed):
    r = rng(seed, "sh")
    rows = p.get("rows", 6); lens = p.get("len", [6, 11])
    rh = H / rows
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    v = np.zeros((H, W)); m = np.zeros((H, W), bool)
    grain = value_noise(W, H, 24, 4, seed_of(seed, "gr"))
    for j in range(rows):
        y0 = int(round(j * rh)); y1 = int(round((j + 1) * rh))
        cuts = [0]
        while cuts[-1] < W:
            cuts.append(cuts[-1] + int(r.integers(lens[0], lens[1] + 1)))
        cuts[-1] = W
        off = int(r.integers(0, W))
        for a, b in zip(cuts[:-1], cuts[1:]):
            tone = r.random() * 0.2
            for xr in range(a, b):
                x = (xr + off) % W
                for y in range(y0, y1):
                    ty = (y - y0) / max(1, (y1 - y0 - 1))
                    edge = xr == a
                    val = 0.62 - 0.5 * (1 - ty) ** 2 + tone + (grain[y, x] - 0.5) * 0.35
                    corner = y == y1 - 1 and (xr == a + 1 or xr == b - 1)
                    if edge or corner:
                        val = 0.05
                    elif y == y1 - 1:
                        val = 0.18  # dark butt edge over the next course
                    elif y == y1 - 2:
                        val = 0.78 + tone * 0.3  # sunlit butt
                    v[y, x] = val
    return _layers(H, W, [(np.ones((H, W), bool), v, ramp_from(p["ramp"]), 0.5)])


# ------------------------------------------------------------- thatch / reed
def thatch(p, W, H, seed):
    rows = p.get("rows", 3)
    rh = H / rows
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    ty = (yy % rh) / rh
    strands = value_noise(W, H, p.get("strands", 32), 3 * rows, seed_of(seed, "st"))
    fine = value_noise(W, H, 64, 8 * rows, seed_of(seed, "f"))
    v = 0.12 + 0.62 * ty ** 0.8 + (strands - 0.5) * 0.6 + (fine - 0.5) * 0.35
    tip = ty > 0.9
    v[tip] = v[tip] - 0.45 * (fine[tip] > 0.45)
    return _layers(H, W, [(np.ones((H, W), bool), v, ramp_from(p["ramp"]), 0.7)])


# ------------------------------------------------------------- ground: grass / dirt / sand
def ground(p, W, H, seed):
    n1 = fbm(W, H, 4, 4, seed_of(seed, "a"), 5)
    n2 = value_noise(W, H, 32, 32, seed_of(seed, "b"))
    clumps = fbm(W, H, 8, 8, seed_of(seed, "c"), 3)
    r = rng(seed, "ground")
    pts = jitter_grid(W, H, p.get("tufts", 10), p.get("tufts", 10), 0.9, r)
    f1, f2, idx = voronoi(W, H, pts)
    tuft = np.clip(1 - f1 / (W / p.get("tufts", 10) * 0.75), 0, 1)
    shade = lambert(normals(tuft * p.get("relief", 4.0) + n1 * 2, 1.0), 0.2)
    v = 0.1 + 0.75 * shade * (0.7 + 0.3 * n1) + (n2 - 0.5) * p.get("speck", 0.12)
    layers = [(np.ones((H, W), bool), v, ramp_from(p["ramp"]), 0.9)]
    if "blades_ramp" in p:
        # short vertical blades: a bright pixel over a dark one where clumps are high
        bl = (n2 > p.get("blades", 0.8)) & (shade > 0.6)
        tip = bl
        base = np.roll(bl, 1, 0) & ~bl
        layers.append((base, np.full((H, W), 0.15), ramp_from(p["blades_ramp"]), 0))
        layers.append((tip, 0.6 + 0.4 * clumps, ramp_from(p["blades_ramp"]), 0))
    if "patch_ramp" in p:
        pm = fbm(W, H, 3, 3, seed_of(seed, "p"), 4) > p.get("patch", 0.62)
        layers.insert(1, (pm, 0.3 + 0.5 * n1, ramp_from(p["patch_ramp"]), 0.9))
    return _layers(H, W, layers)


# ------------------------------------------------------------- ornament bands
def meander_mask(w, h, unit):
    """Greek key: binary pattern of period 'unit' px, height h. Built from the classic 5x5 key cell."""
    key = np.array([[1, 1, 1, 1, 1],
                    [0, 0, 0, 0, 1],
                    [1, 1, 1, 0, 1],
                    [1, 0, 0, 0, 1],
                    [1, 0, 1, 1, 1]], bool)
    ys = np.minimum((np.arange(h) * 5) // max(1, h), 4)
    xs = ((np.arange(w) * 5) // max(1, unit)) % 5
    return key[ys][:, xs]


def wave_mask(w, h, unit):
    yy, xx = np.mgrid[0:h, 0:w].astype(float)
    y = (np.sin(xx / unit * 2 * np.pi) * 0.35 + 0.5) * (h - 1)
    return np.abs(yy - y) < 1.0


def zigzag_mask(w, h, unit):
    yy, xx = np.mgrid[0:h, 0:w].astype(float)
    tri = np.abs(((xx / unit) % 1) * 2 - 1) * (h - 2) + 1
    slope = 2 * (h - 2) / unit
    return np.abs(yy - tri) / np.sqrt(1 + slope * slope) < 0.8


PATTERNS = {"meander": meander_mask, "wave": wave_mask, "zigzag": zigzag_mask}


def band(img, b, seed):
    H, W = img.shape[:2]
    y = int(b["y"] * H); bh = b.get("h", 10)
    pal = ramp_from(b["ramp"])
    m = PATTERNS[b["pattern"]](W, bh - 4, b.get("unit", 10))
    seg = img[y:y + bh].copy()
    seg[0, :, :3] = pal[1]; seg[-1, :, :3] = pal[1]
    seg[1, :, :3] = pal[-2]; seg[-2, :, :3] = pal[-2]
    inner = seg[2:-2]
    inner[m, :3] = pal[b.get("ink", 2)]
    img[y:y + bh] = seg
    return img


MATERIALS = {
    "blocks": blocks, "stones": stones, "plaster": plaster, "logs": logs, "planks": planks,
    "roof_tiles": roof_tiles, "shingles": shingles, "thatch": thatch, "ground": ground,
}
