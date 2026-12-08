"""LR-256: G-buffer from decor.py -> pixel art (same look as pixelize3 for pawns, but per-pixel ramps,
so textured albedo works; light = sun pass with cast shadows, AO, hue-shifted bands, coloured lines).

  python pixel_decor.py gbuf_base out.png [depth_line_m]
"""
import sys

import numpy as np
from PIL import Image, ImageFilter

L = np.array([-0.55, 0.62, 0.56]); L /= np.linalg.norm(L)
RIM = np.array([0.8, 0.25, -0.1]); RIM /= np.linalg.norm(RIM)
COOL = np.array([72, 62, 118], float)
WARM = np.array([255, 236, 170], float)
CUTS = (0.3, 0.52, 0.74)
SHADOW = np.array([255, 0, 255])
NEAR, FAR = 40.0, 60.0  # decor.ovr depth range, metres


def mix(a, b, t):
    return a * (1 - t) + b * t


def load(base, kind):
    im = Image.open(f"{base}_{kind}.png")
    if kind == "depth":
        return np.array(im).astype(float) / 65535 * (FAR - NEAR) + NEAR
    if kind == "albedo":
        return np.array(im.convert("RGBA")).astype(float)
    if kind == "normal":
        n = np.array(im.convert("RGB")).astype(float) / 255 * 2 - 1
        n[..., 2] *= -1  # Blender camera space looks down -Z: make +Z point at the viewer
        return n
    if kind in ("lit", "ao"):  # 3x3 median: drop sampling speckles, keep shadow edges
        im = im.convert("L").filter(ImageFilter.MedianFilter(3))
    return np.array(im.convert("L")).astype(float) / 255


def ramps(c):
    """c: (..., 3) -> (..., 5, 3): 4 light steps + line colour, shadows cool, lights warm"""
    s0 = mix(c * 0.55, COOL, 0.28); s1 = mix(c * 0.78, COOL, 0.12); s2 = c; s3 = mix(c * 1.08, WARM, 0.22)
    line = mix(c * 0.32, COOL * 0.5, 0.3)
    return np.clip(np.stack([s0, s1, s2, s3, line], -2), 0, 255)


def despeckle(out, mask, passes=2):
    """pixel-art cleanup: an orphan pixel (unlike all 4 neighbours) takes the colour most of them share"""
    for _ in range(passes):
        c = out[..., :3].astype(np.int32)
        key = (c[..., 0] << 16) | (c[..., 1] << 8) | c[..., 2]
        nb = [np.roll(np.roll(key, dy, 0), dx, 1) for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0))]
        orphan = mask & np.all([key != k for k in nb], axis=0)
        best = nb[0].copy(); bestn = np.zeros_like(key)
        for k in nb:
            n = sum((k == q).astype(np.int32) for q in nb)
            upd = n > bestn
            best = np.where(upd, k, best); bestn = np.where(upd, n, bestn)
        fix = orphan & (bestn >= 2)
        out[fix, 0] = (best[fix] >> 16) & 255; out[fix, 1] = (best[fix] >> 8) & 255; out[fix, 2] = best[fix] & 255
    return out


def pixelize(base, line_m=0.12):
    a = load(base, "albedo"); n = load(base, "normal"); d = load(base, "depth")
    ao = load(base, "ao"); glow = load(base, "glow"); lit = load(base, "lit")
    m = a[..., 3] > 127
    H, W = m.shape
    shadow = m & (np.abs(a[..., :3] - SHADOW).sum(2) < 60)
    body = m & ~shadow
    nn = n / np.maximum(np.linalg.norm(n, axis=2, keepdims=True), 1e-6)
    # smooth Lambert from normals; the sun pass only says where a cast shadow falls (noise-free bands)
    lam_n = np.clip((nn * L).sum(2), 0, 1)
    litn = np.clip(lit / max(np.percentile(lit[body], 99.5) if body.any() else 1, 1e-3), 0, 1)
    shade = (litn < lam_n * 0.45) & (lam_n > 0.08)
    shade = np.array(Image.fromarray((shade * 255).astype(np.uint8)).filter(ImageFilter.MedianFilter(5))) > 127
    lam = np.where(shade, lam_n * 0.2, lam_n)
    light = (0.14 + 0.86 * lam) * (0.45 + 0.55 * ao)
    band = np.digitize(light, CUTS)
    rim = (np.clip((nn * RIM).sum(2), 0, 1) > 0.72) & (nn[..., 2] < 0.45)
    band = np.where(rim & (band < 3), band + 1, band)
    # light bands are smoothed 3x3 (median): no lone lit pixels in a shadow, no lone dark ones in light
    band = np.array(Image.fromarray((band * 60).astype(np.uint8)).filter(ImageFilter.MedianFilter(3))) // 60
    R = ramps(a[..., :3])
    out = np.zeros((H, W, 4), np.uint8)
    pick = np.take_along_axis(R, band[..., None, None].repeat(3, -1), 2)[..., 0, :]
    out[..., :3] = pick.astype(np.uint8); out[..., 3] = np.where(body, 255, 0)
    g = body & (glow > 0.5)
    out[g, :3] = np.clip(a[g, :3] * 1.05, 0, 255).astype(np.uint8)
    # inner lines at depth gaps: the farther pixel next to a nearer one gets its line colour
    line = np.zeros_like(body)
    for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
        q = np.roll(np.roll(d, dy, 0), dx, 1); qm = np.roll(np.roll(body, dy, 0), dx, 1)
        line |= body & qm & (q < d - line_m)
    line &= ~g
    out[line, :3] = R[line][:, 4].astype(np.uint8)
    # outer outline: ring pixels take the line colour of a body neighbour
    for dy, dx in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        nb = np.roll(np.roll(body, -dy, 0), -dx, 1)
        ring = ~body & nb & (out[..., 3] == 0)
        src = np.roll(np.roll(R[..., 4, :], -dy, 0), -dx, 1)
        out[ring, :3] = src[ring].astype(np.uint8); out[ring, 3] = 255
    out = despeckle(out, body & ~line & ~g)
    # shadow catcher: only where the sun is blocked (cast shadow) or ambient light is (contact shadow)
    if shadow.any():
        ref = np.percentile(lit[shadow], 98) or 1.0
        cast = shadow & (lit < ref * 0.5)
        cast = np.array(Image.fromarray((cast * 255).astype(np.uint8)).filter(ImageFilter.MedianFilter(3))) > 127
        contact = shadow & (ao < 0.72)
        sh = (cast | contact) & shadow & (out[..., 3] == 0)
        out[sh] = (34, 28, 48, 110)
        deep = sh & cast & contact & (ao < 0.5)
        out[deep] = (30, 24, 44, 150)
    return out


if __name__ == "__main__":
    base, dst = sys.argv[1], sys.argv[2]
    lm = float(sys.argv[3]) if len(sys.argv) > 3 else 0.12
    Image.fromarray(pixelize(base, lm), "RGBA").save(dst)
