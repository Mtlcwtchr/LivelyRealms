"""LR-356: the main menu's background picture (content/ui/menu_bg.png), drawn here, our own art.

A dusk over a southern coast: the sky, the sun low on the right, the sea, hills in layers, a temple
on a height and cypresses. Flat painted layers with a little grain. The menu's dark lies on the left
third, so the picture keeps its interest on the right.

    python tools/ui/make_menu_bg.py [out.png] [--w 1920 --h 1080 --seed 7]
"""
import argparse
import math

import numpy as np
from PIL import Image, ImageDraw, ImageFilter


def lerp(a, b, t):
    return tuple(int(round(x + (y - x) * t)) for x, y in zip(a, b))


def ridge(rng, w, base, amp, octaves=4, scale=1.0):
    xs = np.arange(w, dtype=np.float64)
    y = np.full(w, float(base))
    for o in range(octaves):
        f = (o + 1) ** 1.7 * scale / w * 2 * math.pi
        ph = rng.uniform(0, 2 * math.pi)
        y += amp / (o + 1) ** 1.3 * np.sin(xs * f + ph)
    return y


def fill_below(img, ys, colour):
    d = ImageDraw.Draw(img)
    w, h = img.size
    pts = [(0, h)] + [(x, float(ys[x])) for x in range(w)] + [(w, h)]
    d.polygon(pts, fill=colour)


def cypress(d, x, ground, hgt, colour):
    wd = hgt * 0.16
    pts = [(x, ground - hgt)]
    for i in range(1, 9):
        t = i / 8
        r = wd * math.sin(math.pi * min(1.0, t * 1.15)) * (0.55 + 0.45 * t)
        pts.append((x + r, ground - hgt + hgt * t))
    for i in range(8, 0, -1):
        t = i / 8
        r = wd * math.sin(math.pi * min(1.0, t * 1.15)) * (0.55 + 0.45 * t)
        pts.append((x - r, ground - hgt + hgt * t))
    d.polygon(pts, fill=colour)


def temple(d, cx, ground, s, colour):
    w = 260 * s
    x0 = cx - w / 2
    # steps
    for i in range(3):
        d.rectangle([x0 - (3 - i) * 8 * s, ground - (i + 1) * 7 * s, x0 + w + (3 - i) * 8 * s, ground - i * 7 * s], fill=colour)
    top = ground - 21 * s
    colh = 120 * s
    n = 8
    for i in range(n):
        x = x0 + 10 * s + i * (w - 20 * s) / (n - 1)
        d.rectangle([x - 7 * s, top - colh, x + 7 * s, top], fill=colour)
    d.rectangle([x0 - 6 * s, top - colh - 18 * s, x0 + w + 6 * s, top - colh], fill=colour)
    d.polygon([(x0 - 10 * s, top - colh - 18 * s), (cx, top - colh - 62 * s), (x0 + w + 10 * s, top - colh - 18 * s)], fill=colour)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default="content/ui/menu_bg.png")
    ap.add_argument("--w", type=int, default=1920)
    ap.add_argument("--h", type=int, default=1080)
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--grain", type=int, default=0, help="noise +-N per pixel (0: none, the file stays small)")
    a = ap.parse_args()
    W, H = a.w, a.h
    rng = np.random.default_rng(a.seed)
    k = H / 1080

    # sky: deep blue at the top to amber over the sea
    sky = np.zeros((H, W, 3), dtype=np.float64)
    stops = [(0.0, (38, 40, 66)), (0.35, (92, 70, 92)), (0.6, (196, 118, 82)), (0.72, (236, 170, 104)), (1.0, (240, 190, 120))]
    for y in range(H):
        t = y / H
        for (t0, c0), (t1, c1) in zip(stops, stops[1:]):
            if t0 <= t <= t1:
                sky[y, :] = lerp(c0, c1, (t - t0) / (t1 - t0))
                break
    # the sun's glow
    sx, sy, sr = W * 0.74, H * 0.6, 56 * k
    yy, xx = np.mgrid[0:H, 0:W]
    dist = np.hypot(xx - sx, (yy - sy) * 1.2)
    glow = np.clip(1 - dist / (W * 0.45), 0, 1) ** 2.2
    sky += glow[..., None] * np.array([70, 48, 20])
    disc = np.clip((sr - np.hypot(xx - sx, yy - sy)) / 2.0, 0, 1)
    sky = sky * (1 - disc[..., None]) + disc[..., None] * np.array([255, 226, 170])
    img = Image.fromarray(np.clip(sky, 0, 255).astype(np.uint8), "RGB")

    # thin clouds in bands
    clouds = Image.new("L", (W, H), 0)
    cd = ImageDraw.Draw(clouds)
    for _ in range(18):
        cy = rng.uniform(0.12, 0.5) * H
        cx = rng.uniform(-0.1, 1.1) * W
        cw = rng.uniform(0.12, 0.35) * W
        ch = rng.uniform(4, 12) * k
        cd.ellipse([cx - cw / 2, cy - ch, cx + cw / 2, cy + ch], fill=int(rng.uniform(40, 90)))
    clouds = clouds.filter(ImageFilter.GaussianBlur(6 * k))
    img = Image.composite(Image.new("RGB", (W, H), (250, 196, 150)), img, clouds)

    # the sea
    sea_y = int(H * 0.66)
    d = ImageDraw.Draw(img)
    for y in range(sea_y, H):
        t = (y - sea_y) / (H - sea_y)
        d.line([(0, y), (W, y)], fill=lerp((150, 104, 92), (46, 44, 60), t ** 0.6))
    # the sun's path on the water
    for i in range(60):
        y = sea_y + 3 + i * (H - sea_y) / 60
        half = (18 + i * 2.2) * k * rng.uniform(0.6, 1.2)
        d.line([(sx - half, y), (sx + half, y)], fill=(244, 196, 130), width=max(1, int(2 * k)))

    # far islands, mid hills, the near height with the temple
    far = ridge(rng, W, sea_y - 26 * k, 22 * k, 3, 1.4)
    far[: int(W * 0.18)] = sea_y + 5
    fill_below(img, np.minimum(far, sea_y + 1), (120, 84, 96))
    mid = ridge(rng, W, H * 0.78, 34 * k, 4, 1.1) - np.linspace(0, 60 * k, W)
    fill_below(img, mid, (70, 54, 66))
    xs = np.arange(W)
    near = H * 0.9 - 190 * k * np.exp(-(((xs - W * 0.58) / (W * 0.16)) ** 2)) + ridge(rng, W, 0, 10 * k, 3, 2.0)
    fill_below(img, near, (34, 27, 34))

    d = ImageDraw.Draw(img)
    tx = int(W * 0.58)
    temple(d, tx, float(near[tx]) + 4 * k, 0.9 * k, (34, 27, 34))
    for fx, fh in [(0.44, 150), (0.465, 120), (0.7, 170), (0.725, 130), (0.86, 210), (0.885, 160), (0.94, 240)]:
        x = int(W * fx)
        cypress(d, x, float(near[min(W - 1, x)]) + 6 * k, fh * k, (26, 21, 27))
    # a fore-slope on the right, darkest
    fore = H * 1.02 - 120 * k * np.clip((xs - W * 0.78) / (W * 0.22), 0, 1) ** 1.5
    fill_below(img, fore, (20, 16, 20))
    d = ImageDraw.Draw(img)
    for fx, fh in [(0.965, 330), (0.99, 280)]:
        x = int(W * fx)
        cypress(d, x, float(fore[min(W - 1, x)]) + 10 * k, fh * k, (16, 13, 17))

    # grain (off by default), so the flat layers read as painted
    arr = np.asarray(img).astype(np.int16)
    if a.grain > 0:
        arr += rng.integers(-a.grain, a.grain + 1, size=(H, W, 1), dtype=np.int16)
    img = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), "RGB")
    img.save(a.out, optimize=True)
    print("menu_bg:", a.out, W, "x", H)


if __name__ == "__main__":
    main()
