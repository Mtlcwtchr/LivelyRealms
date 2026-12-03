#!/usr/bin/env python3
"""LR-185: what time leaves on a wall's panel and on a roof's covering, by masks, as texture
painting tools do it (Substance's mask builder and its dirt, leak and moss generators):

  height    the picture's own relief, taken from its brightness (stones stand out, joints sink)
  cavity    how deep a point sits under its surroundings (the blurred height minus the height):
            dirt and moss gather in the joints
  position  the height over the ground: the splash zone and the damp at a wall's foot
  leaks     streaks running down from under the eave, each from its own source, of its own length
  grunge    layered noise (repeating along the wall) that breaks every mask up

The masks are levelled and combined, then: dirt and leaks darken and tint the picture, moss
is laid as its own relief and lit by its normals (the game's light: from the upper left),
chips and cracks are cut into the height and lit the same way, and the result goes back to
the picture's own palette (plus its darker tones and the moss's ramp) through an ordered
dither, so it stays pixel art. pack.py calls wall() and roof()."""
import zlib
import numpy as np
from PIL import Image
from scipy import ndimage

PX = 32
MOSS = np.array([(34, 52, 26), (50, 76, 34), (74, 104, 42), (104, 134, 56), (140, 160, 78)], float)
LICHEN = np.array([(186, 184, 140), (214, 208, 164)], float)
DIRT = np.array((58, 44, 30), float)
BAYER = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], float) / 16.0 - 0.47)


def _smooth(t):
    return t * t * (3 - 2 * t)


def vnoise(w, h, cell, rng, wrap_y=False):
    """value noise 0..1 that repeats along x (and along y when asked)"""
    gw = max(1, round(w / cell))
    gh = max(1, round(h / cell))
    g = rng.random((gh + (0 if wrap_y else 2), gw))
    xs = np.arange(w) * gw / w
    ys = np.arange(h) * gh / h
    x0 = np.floor(xs).astype(int)
    y0 = np.floor(ys).astype(int)
    tx = _smooth(xs - x0)[None, :]
    ty = _smooth(ys - y0)[:, None]
    x1 = (x0 + 1) % gw
    y1 = (y0 + 1) % g.shape[0] if wrap_y else y0 + 1
    a = g[y0][:, x0] * (1 - tx) + g[y0][:, x1] * tx
    b = g[y1][:, x0] * (1 - tx) + g[y1][:, x1] * tx
    return a * (1 - ty) + b * ty


def fbm(w, h, cell, rng, wrap_y=False):
    n = vnoise(w, h, cell, rng, wrap_y) * 4 + vnoise(w, h, max(2, cell / 2), rng, wrap_y) * 2 + vnoise(w, h, max(2, cell / 4), rng, wrap_y)
    n /= 7.0
    lo, hi = np.percentile(n, 2), np.percentile(n, 98)
    return np.clip((n - lo) / max(1e-6, hi - lo), 0, 1)


def levels(m, lo, hi):
    return np.clip((m - lo) / max(1e-6, hi - lo), 0, 1)


def blur(a, s, wrap_y=False):
    return ndimage.gaussian_filter(a, s, mode=("wrap" if wrap_y else "nearest", "wrap"))


def relief(rgb, wrap_y=False):
    lum = (rgb @ np.array([0.299, 0.587, 0.114])) / 255.0
    hgt = blur(lum, 0.8, wrap_y)
    cav = np.clip(blur(hgt, 3.0, wrap_y) - hgt, 0, None)
    cav = levels(cav, np.percentile(cav, 55), np.percentile(cav, 97))
    return hgt, cav


def lit(height, k, wrap_y=False):
    """the light of a relief: 1 on the flat, more on what faces the upper left, less on what turns away"""
    mode = ("wrap" if wrap_y else "nearest", "wrap")
    gx = ndimage.sobel(height, axis=1, mode=mode[1]) / 8.0
    gy = ndimage.sobel(height, axis=0, mode=mode[0]) / 8.0
    return 1.0 + k * (gx * 0.55 + gy * 0.8)


def palette_of(rgb, extra):
    cols = np.unique(rgb.reshape(-1, 3).astype(np.uint8), axis=0).astype(float)
    if len(cols) > 40:   # an unquantized picture: its commonest tones
        q = Image.fromarray(rgb.astype(np.uint8), "RGB").quantize(28, method=Image.Quantize.MEDIANCUT).getpalette()[:28 * 3]
        cols = np.array(q, float).reshape(-1, 3)
    dark = np.concatenate([cols * 0.84 + DIRT * 0.04, cols * 0.68 + DIRT * 0.1, cols * 0.52 + DIRT * 0.12])
    light = np.clip(cols * 1.12 + 6, 0, 255)
    return np.concatenate([cols, dark, light] + extra)


def to_palette(rgb, pal, dither=6.0):
    h, w, _ = rgb.shape
    d = np.tile(BAYER, (h // 4 + 1, w // 4 + 1))[:h, :w, None] * dither
    flat = (rgb + d).reshape(-1, 3)
    out = np.empty(len(flat), int)
    for i in range(0, len(flat), 8192):   # in pieces: the distances table stays small
        c = flat[i:i + 8192]
        out[i:i + 8192] = ((c[:, None, :] - pal[None, :, :]) ** 2 * np.array([0.9, 1.2, 0.7])).sum(axis=2).argmin(axis=1)
    return pal[out].reshape(h, w, 3)


def moss_layer(mask_v, thr, fine, wrap_y=False):
    """moss where the mask passes the threshold: its own relief lit by its normals -> (on, tone index)"""
    on = mask_v > thr
    on = ndimage.binary_opening(on, iterations=1) | (on & (fine > 0.72))   # clumps, and a few stray specks
    hgt = np.where(on, levels(mask_v, thr, thr + 0.35) * 1.4 + fine * 0.9, 0.0)
    hgt = blur(hgt, 0.7, wrap_y)
    sh = lit(hgt, 2.4, wrap_y) + (fine - 0.5) * 0.35
    idx = np.clip(np.round(1.6 + (sh - 1.0) * 3.2 + levels(mask_v, thr, thr + 0.5) * 1.2), 0, len(MOSS) - 1).astype(int)
    return on, idx


def cut_marks(h, w, rng, chips, cracks, keep_off):
    """chips and cracks as a height that sinks: -> the depth map (0 flat, 1 deepest)"""
    d = np.zeros((h, w))
    for _ in range(chips):
        cx, cy, r = rng.integers(0, w), rng.integers(int(h * 0.15), int(h * 0.92)), rng.uniform(1.4, 3.2)
        if keep_off[cy, cx]:
            continue
        yy, xx = np.mgrid[-5:6, -5:6]
        blob = (np.hypot(xx * rng.uniform(0.7, 1.3), yy) + rng.uniform(-0.6, 0.6, (11, 11)) < r).astype(float)
        for dy in range(11):
            for dx in range(11):
                if blob[dy, dx] and 0 <= cy + dy - 5 < h:
                    d[cy + dy - 5, (cx + dx - 5) % w] = max(d[cy + dy - 5, (cx + dx - 5) % w], 0.7)
    for _ in range(cracks):
        x, y = int(rng.integers(0, w)), int(rng.integers(0, h // 3))
        n = int(rng.integers(h // 5, h // 2))
        for k in range(n):
            if 0 <= y < h:
                d[y, x % w] = max(d[y, x % w], 1.0 if k < n * 0.75 else 0.6)
            r = rng.random()
            if r < 0.55:
                y += 1
            elif r < 0.8:
                y += 1
                x += int(rng.choice((-1, 1)))
            else:
                x += int(rng.choice((-1, 1)))
            if k == n // 3 and rng.random() < 0.6:   # a branch
                bx, by, bd = x, y, int(rng.choice((-1, 1)))
                for _ in range(int(rng.integers(3, 8))):
                    bx += bd
                    by += int(rng.integers(0, 2))
                    if 0 <= by < h:
                        d[by, bx % w] = max(d[by, bx % w], 0.6)
    return d


def wall(panel, name, reps=3, shade=False, wall_m=3.0):
    """a wall's panel (2 m wide, its foot at the bottom) -> the same wall `reps` panels long, aged.
    shade: the side the sun does not reach (more damp and moss)"""
    rng = np.random.default_rng(zlib.crc32(f"{name}:{shade}".encode()))
    src = np.array(panel.convert("RGB"), float)
    rgb = np.tile(src, (1, reps, 1))
    h, w, _ = rgb.shape
    hgt, cav = relief(rgb)
    g1, g2, g3 = fbm(w, h, 40, rng), fbm(w, h, 18, rng), fbm(w, h, 7, rng)
    yf = ((h - 1 - np.arange(h)) / PX)[:, None] * np.ones((1, w))          # metres over the foot
    top = max(0.0, h / PX - wall_m)                                          # the wall's top in the panel, metres from its upper edge
    dt = np.arange(h)[:, None] / PX - top                                    # metres under the eave
    # position: the splash zone and the damp, their upper line ragged by the grunge
    splash = np.clip(1 - yf / (0.25 + 0.55 * g1), 0, 1)
    damp = np.clip(1 - yf / ((0.35 if not shade else 0.6) + (0.9 if not shade else 1.7) * g1 * g2), 0, 1)
    # leaks: sources along the eave, each with its strength and its length, thinning as they run down
    col = vnoise(w, 1, 5, rng)[0]
    src_s = levels(col, 0.62 if not shade else 0.55, 0.9)
    src_s = np.maximum(src_s, np.roll(src_s, 1) * 0.5)
    ln = 0.5 + 1.5 * vnoise(w, 1, 9, rng)[0]
    leak = src_s[None, :] * np.clip(1 - dt / ln[None, :], 0, 1) ** 0.7 * (dt >= -0.05) * (0.55 + 0.45 * g3)
    leak = blur(leak, (1.2, 0.5))
    # the eave's own damp band right under it
    band = np.clip(1 - dt / (0.25 + 0.3 * g2), 0, 1) * (dt >= -0.05) * 0.55
    dirt = np.clip(0.9 * splash ** 1.3 + 0.5 * cav * levels(g2, 0.35, 0.75) + 0.35 * levels(g1, 0.55, 0.95), 0, 1)
    dark = np.clip(0.42 * dirt + 0.34 * leak + 0.22 * band, 0, 0.7)
    # moss: the damp, the joints and the leaks, broken by the grunge
    mv = damp * 0.95 + cav * 0.3 + (g2 - 0.5) * 0.55 + (leak * 0.25 + band * 0.2 if shade else leak * 0.12)
    on, idx = moss_layer(mv, 0.66 if shade else 0.8, g3)
    marks = cut_marks(h, w, rng, chips=int(reps * 3), cracks=int(reps * 0.7 + rng.random()), keep_off=on)
    shade_k = np.clip(lit(blur(-marks, 0.6), 1.5), 0.7, 1.16) * (1 - 0.3 * marks)
    # edge wear: the stones' standing edges rubbed lighter where the grunge lets it
    edge = np.clip(hgt - blur(hgt, 1.6), 0, None)
    edge = levels(edge, np.percentile(edge, 80), np.percentile(edge, 99)) * levels(g2, 0.5, 0.85) * (1 - dirt)
    out = rgb * (1 - dark)[..., None] + DIRT * (dark * 0.35)[..., None]
    out = out * shade_k[..., None] * (1 + 0.1 * edge)[..., None]
    under = np.roll(on, 1, axis=0) & ~on   # the moss's shadow on the wall under it
    under[0] = False
    out[under] *= 0.74
    out = to_palette(np.clip(out, 0, 255), palette_of(src, [MOSS]))
    out[on] = MOSS[idx[on]]
    low = np.roll(on, -1, axis=0) & on & ~np.roll(on, 1, axis=0)   # the clumps' upper pixels catch the light
    out[low] = MOSS[np.clip(idx[low] + 1, 0, len(MOSS) - 1)]
    return Image.fromarray(out.astype(np.uint8), "RGB").convert("RGBA")


def roof(tile, name, reps=2):
    """a covering's tile (2 m by 2 m, the rows across the slope) -> `reps` by `reps` tiles, aged; repeats both ways"""
    rng = np.random.default_rng(zlib.crc32(f"roof:{name}".encode()))
    src = np.array(tile.convert("RGB"), float)
    rgb = np.tile(src, (reps, reps, 1))
    h, w, _ = rgb.shape
    hgt, cav = relief(rgb, True)
    g1, g2, g3 = fbm(w, h, 44, rng, True), fbm(w, h, 16, rng, True), fbm(w, h, 6, rng, True)
    # the sun and the rain: patches bleached lighter, patches gone dark, dirt lying in the grooves
    tone = 1 + 0.1 * (g1 - 0.5) * 2 - 0.16 * levels(g2 * g1, 0.38, 0.7)
    grime = np.clip(0.5 * cav * levels(g2, 0.3, 0.7) + 0.2 * levels(g1, 0.6, 0.95), 0, 0.6)
    # streaks down the slope from where the dirt gathers
    seed = levels(vnoise(w, h, 5, rng, True) * g1, 0.5, 0.62)
    streak = np.zeros((h, w))
    acc = np.zeros(w)
    for _ in range(2):   # twice round, so the streaks join over the repeat
        for y in range(h):
            acc = np.maximum(acc * 0.93, seed[y])
            streak[y] = acc
    grime = np.clip(grime + 0.2 * streak * (0.5 + 0.5 * g3), 0, 0.65)
    mv = cav * 0.75 * levels(g1, 0.3, 0.75) + (g2 - 0.5) * 0.9 + (g1 - 0.5) * 0.7 + streak * 0.15   # in patches, not all over
    on, idx = moss_layer(mv, 0.78, g3, True)
    lich = (levels(g3 * g2, 0.5, 0.62) > 0.5) & (rng.random((h, w)) < 0.14) & ~on & (cav < 0.3)
    out = rgb * tone[..., None] * (1 - grime)[..., None] + DIRT * (grime * 0.3)[..., None]
    under = np.roll(on, 1, axis=0) & ~on
    out[under] *= 0.76
    out = to_palette(np.clip(out, 0, 255), palette_of(src, [MOSS, LICHEN]), 5.0)
    out[on] = MOSS[idx[on]]
    out[lich] = LICHEN[(rng.random((h, w)) < 0.4).astype(int)[lich]]
    return Image.fromarray(out.astype(np.uint8), "RGB").convert("RGBA")
