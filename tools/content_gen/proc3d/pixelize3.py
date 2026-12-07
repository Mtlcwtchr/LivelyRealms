"""LR-246 probe v3: G-buffer (albedo, normal, depth, AO) -> pixel art.

- light: Lambert from top-left-front, times AO (creases, under the hair, folds), quantised to 4 bands;
- ramp per material: shadows drift toward a cool violet, lights toward warm yellow (hue-shifted);
- rim: a thin lit edge on the side away from the key light;
- lines: coloured outer outline (darkest step of the neighbour), inner lines only at real depth gaps;
- shadow: the magenta disc under floating bodies becomes a soft 50 % shadow.

  python pixelize3.py gbuf_dir name dirs frames out.png
"""
import colorsys
import sys

import numpy as np
from PIL import Image

L = np.array([-0.55, 0.62, 0.56]); L /= np.linalg.norm(L)
RIM = np.array([0.8, 0.25, -0.1]); RIM /= np.linalg.norm(RIM)
COOL = np.array([72, 62, 118], float)
WARM = np.array([255, 236, 170], float)
CUTS = (0.3, 0.52, 0.74)
SHADOW = np.array([255, 0, 255])


def mix(a, b, t):
    return a * (1 - t) + b * t


def ramp_of(rgb):
    c = np.array(rgb, float)
    h, l, s = colorsys.rgb_to_hls(*(c / 255))
    steps = [mix(c * 0.55, COOL, 0.28), mix(c * 0.78, COOL, 0.12), c, mix(c * 1.08, WARM, 0.22)]
    line = mix(c * 0.32, COOL * 0.5, 0.3)
    return np.clip(np.array(steps + [line]), 0, 255).astype(np.uint8)


def load(base, kind, mode):
    return np.array(Image.open(f"{base}_{kind}.png").convert(mode))


def pixelize(base):
    a = load(base, "albedo", "RGBA").astype(int)
    n = load(base, "normal", "RGB").astype(float) / 255 * 2 - 1
    d = load(base, "depth", "L").astype(float) / 255
    ao = load(base, "ao", "L").astype(float) / 255
    m = a[..., 3] > 127
    H, W = m.shape
    shadow = m & (np.abs(a[..., :3] - SHADOW).sum(2) < 60)
    body = m & ~shadow
    cols, cnt = np.unique(a[body][:, :3], axis=0, return_counts=True)
    keys = cols[cnt >= 2] if (cnt >= 2).any() else cols
    idx = np.abs(a[..., :3].reshape(-1, 1, 3) - keys[None]).sum(2).argmin(1).reshape(H, W)
    ramps = [ramp_of(k) for k in keys]
    nn = n / np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-6)
    lam = np.clip((nn * L).sum(2), 0, 1)
    light = (0.12 + 0.88 * lam) * (0.45 + 0.55 * ao)
    band = np.digitize(light, CUTS)
    rim = (np.clip((nn * RIM).sum(2), 0, 1) > 0.72) & (nn[..., 2] < 0.45)
    band = np.where(rim & (band < 3), band + 1, band)
    out = np.zeros((H, W, 4), np.uint8)
    for i, rp in enumerate(ramps):
        sel = body & (idx == i)
        out[sel, :3] = rp[band[sel]]
        out[sel, 3] = 255
    # inner lines at depth gaps (nearer neighbour), drawn on the farther pixel
    line = np.zeros_like(body)
    for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
        q = np.roll(np.roll(d, dy, 0), dx, 1); qm = np.roll(np.roll(body, dy, 0), dx, 1)
        line |= body & qm & (q < d - 0.02)
    for i, rp in enumerate(ramps):
        sel = line & (idx == i)
        out[sel, :3] = rp[4]
    # outer outline
    p = np.pad(body, 1)
    ring = (p[:-2, 1:-1] | p[2:, 1:-1] | p[1:-1, :-2] | p[1:-1, 2:]) & ~body
    for y, x in zip(*np.where(ring)):
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            yy, xx = y + dy, x + dx
            if 0 <= yy < H and 0 <= xx < W and body[yy, xx]:
                out[y, x, :3] = ramps[idx[yy, xx]][4]; out[y, x, 3] = 255
                break
    # ground shadow under the body (only where nothing else is drawn)
    sh = shadow & (out[..., 3] == 0)
    out[sh] = (34, 28, 48, 110)
    return out


def sheet(gdir, name, dirs, frames):
    tiles = [[pixelize(f"{gdir}/{name}_{d}_{f}") for f in range(frames)] for d in dirs]
    F = tiles[0][0].shape[0]
    out = np.zeros((len(dirs) * F, frames * F, 4), np.uint8)
    for r, row in enumerate(tiles):
        for c, t in enumerate(row):
            out[r * F:(r + 1) * F, c * F:(c + 1) * F] = t
    return out


if __name__ == "__main__":
    g, name, dirs, frames, dst = sys.argv[1:6]
    Image.fromarray(sheet(g, name, dirs, int(frames)), "RGBA").save(dst)
