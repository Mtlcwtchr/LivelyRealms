"""LR-246 probe: G-buffer (albedo, camera normal, depth) -> pixel art.

Toon bands of a hue-shifted ramp per material, coloured outline outside the silhouette, inner lines
where a nearer part overlaps a farther one (by depth), no anti-aliasing. Same idea as the
"3D rendered as pixel art" pipelines (Dead Cells, t3ssel8r): the model is 3D, the look is pixel art.

  python pixelize.py gbuf_dir name dirs frames out.png
"""
import colorsys
import sys

import numpy as np
from PIL import Image

L = np.array([-0.55, 0.6, 0.58]); L /= np.linalg.norm(L)
BANDS = (0.45, 0.68, 0.9)


def ramp_of(rgb):
    r, g, b = [c / 255 for c in rgb]
    h, l, s = colorsys.rgb_to_hls(r, g, b)
    out = []
    for dl, dh, ds in ((-0.22, -0.03, 0.04), (-0.1, -0.015, 0.02), (0, 0, 0), (0.09, 0.015, -0.05), (-0.45, -0.04, 0.0)):
        ll = min(0.95, max(0.04, l + dl if dl > -0.4 else l * 0.35))
        rr, gg, bb = colorsys.hls_to_rgb((h + dh) % 1, ll, min(1, max(0, s + ds)))
        out.append((round(rr * 255), round(gg * 255), round(bb * 255)))
    return np.array(out, np.uint8)  # 0..3 bands dark->light, 4 = line colour


def pixelize(base):
    a = np.array(Image.open(base + "_albedo.png").convert("RGBA")).astype(int)
    n = np.array(Image.open(base + "_normal.png").convert("RGB")).astype(float) / 255 * 2 - 1
    d = np.array(Image.open(base + "_depth.png").convert("L")).astype(float) / 255
    m = a[..., 3] > 127
    H, W = m.shape
    cols, cnt = np.unique(a[m][:, :3], axis=0, return_counts=True)
    keys = cols[cnt >= 2] if (cnt >= 2).any() else cols
    flat = a[..., :3].reshape(-1, 1, 3)
    idx = np.abs(flat - keys[None]).sum(2).argmin(1).reshape(H, W)
    ramps = [ramp_of(k) for k in keys]
    nn = n / np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-6)
    sh = 0.3 + 0.7 * np.clip((nn * L).sum(2), 0, 1)
    band = np.digitize(sh, BANDS)
    out = np.zeros((H, W, 4), np.uint8)
    for i, rp in enumerate(ramps):
        sel = m & (idx == i)
        out[sel, :3] = rp[band[sel]]
        out[sel, 3] = 255
    # inner lines: neighbour (right/down/left/up) is nearer by > eps -> this pixel is a line
    eps = 0.012
    line = np.zeros_like(m)
    for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
        q = np.roll(np.roll(d, dy, 0), dx, 1); qm = np.roll(np.roll(m, dy, 0), dx, 1)
        line |= m & qm & (q < d - eps)
    for i, rp in enumerate(ramps):
        sel = line & (idx == i)
        out[sel, :3] = rp[4]
    # outer outline: darkest line colour of the neighbouring material
    p = np.pad(m, 1)
    ring = (p[:-2, 1:-1] | p[2:, 1:-1] | p[1:-1, :-2] | p[1:-1, 2:]) & ~m
    for y, x in zip(*np.where(ring)):
        for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            yy, xx = y + dy, x + dx
            if 0 <= yy < H and 0 <= xx < W and m[yy, xx]:
                c = ramps[idx[yy, xx]][4]
                out[y, x, :3] = (c * 0.8).astype(np.uint8); out[y, x, 3] = 255
                break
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
