#!/usr/bin/env python3
"""LR-203: the rooms' floors by the belt's set, plain and seamless (out2/<set>/floor.png), and the village
things codex drew but the game still drew with the old 16 px icons (out3/<thing>.png: the campfire, the drying rack).

The first floors (LR-182) were codex's 2 m squares made seamless by an edge blend: they repeated every 2 m and
carried decor in the picture (a hearth in the Norse planks, mats on the Nile clay, a carpet's medallions in the
steppe, a wave frieze in the Hellenic mosaic). Now a floor is a 4 m texture (128 px, 32 px a metre) that wraps
by construction or by a cross-fade of codex's ground sheets, with no single thing drawn in it:

  hellenic      limestone flags (codex raw6/ground_paving_hellenic, lighter)
  nilotic       beaten earth (codex raw5/ground_floor)
  mesopotamian  baked brick pavers (codex raw6/ground_paving_nile)
  forest        beaten earth with rushes (codex raw5/ground_floor, cooler and darker)
  norse         wide planks in staggered courses (drawn here)
  steppe        felt over the floor of a tent (drawn here)

Run, then pack.py and gen_normals_2d.py:
  python3 tools/content_gen/vibe_art/floors.py
  python3 tools/content_gen/vibe_art/pack.py
  python3 tools/content_gen/gen_normals_2d.py
The check: tools/content_gen/vibe_art/floors_check.py (wrap seams, no lone blob of decor).
"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
PX = 32           # art px a metre
PERIOD_M = 4      # a floor repeats every 4 m
N = PX * PERIOD_M
SETS = ["hellenic", "nilotic", "mesopotamian", "forest", "norse", "steppe"]


def tileable(a, k):
    """a cross-fade of k px at each edge with the opposite one, both ways (as gen_ground_tiles.py)"""
    a = a.astype(float)
    n = a.shape[0]
    for ax in (0, 1):
        a = np.moveaxis(a, ax, 0)
        for i in range(k):
            w = 0.5 * (1 - (i + 0.5) / k)
            lo, hi = a[i].copy(), a[n - 1 - i].copy()
            a[i] = lo * (1 - w) + hi * w
            a[n - 1 - i] = hi * (1 - w) + lo * w
        a = np.moveaxis(a, 0, ax)
    return a


def quant(a, colours=24):
    im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB")
    return im.quantize(colors=colours, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGBA")


def from_sheet(rel, gain=1.0, tint=(1.0, 1.0, 1.0), lift=0.0, crop=1.0):
    """codex's ground sheet: a square from its middle (crop of the side), brought to N px, wrapped, toned"""
    im = Image.open(os.path.join(HERE, rel)).convert("RGB")
    s = int(min(im.size) * crop)
    x0, y0 = (im.width - s) // 2, (im.height - s) // 2
    im = im.crop((x0, y0, x0 + s, y0 + s)).resize((N * 2, N * 2), Image.Resampling.BOX)
    a = tileable(np.array(im), N // 5)
    a = np.array(Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB").resize((N, N), Image.Resampling.BOX)).astype(float)
    m = a.mean(axis=(0, 1))
    a = m + (a - m) * gain + lift
    return quant(a * np.array(tint))


def noise(rng, sigma_px, shape=(N, N), sigma_y=None):
    """periodic smooth noise (filtered in the frequency domain: it wraps by itself), -1..1; sigma_y: another along y"""
    w = rng.standard_normal(shape)
    fy = np.fft.fftfreq(shape[0])[:, None]
    fx = np.fft.fftfreq(shape[1])[None, :]
    sy = sigma_px if sigma_y is None else sigma_y
    g = np.exp(-2 * np.pi ** 2 * ((sigma_px * fx) ** 2 + (sy * fy) ** 2))
    n = np.real(np.fft.ifft2(np.fft.fft2(w) * g))
    return n / (np.abs(n).max() + 1e-9)


def planks(seed=2031):
    """Norse: wide planks along the rows, staggered butt joints, a grain along each, a lit upper edge"""
    rng = np.random.default_rng(seed)
    base = np.array([112, 80, 50], float)   # the wood of the Norse set (its column #6b4a2c, a shade lighter)
    a = np.zeros((N, N, 3))
    W = 8                                      # a plank 0.25 m: 7 px of board, 1 px of gap
    grain = noise(rng, 9, sigma_y=0.5) * 0.7 + noise(rng, 5) * 0.3   # streaks along the board
    for r in range(N // W):
        y0 = r * W
        # the joints of this course: lengths 1.5..4 m, wrapping round the 4 m period
        xs, x = [], int(rng.integers(0, N))
        start = x
        while True:
            xs.append(x % N)
            x += int(rng.integers(PX * 3 // 2, PX * 4))
            if x - start >= N - PX:
                break
        xs = sorted(set(xs))
        for i, j0 in enumerate(xs):
            j1 = xs[(i + 1) % len(xs)] + (N if i + 1 == len(xs) else 0)
            tone = 1.0 + rng.uniform(-0.12, 0.10)
            hue = np.array([1.0, 1.0 + rng.uniform(-0.03, 0.03), 1.0 + rng.uniform(-0.06, 0.04)])
            for xx in range(j0, j1):
                c = xx % N
                for yy in range(y0, y0 + W):
                    g = grain[yy, c]
                    v = base * tone * hue * (1 + 0.16 * g)
                    if yy == y0 + W - 1:
                        v = base * 0.42                # the gap between the planks
                    elif yy == y0:
                        v = v * 1.12                   # the lit upper edge (the light comes from the north-west)
                    elif yy == y0 + W - 2:
                        v = v * 0.88
                    a[yy, c] = v
            a[y0:y0 + W - 1, j0 % N] = base * 0.55     # the butt joint
            if rng.random() < 0.5:                     # a nail pair at the joint
                for yy in (y0 + 2, y0 + W - 3):
                    a[yy, (j0 + 2) % N] = base * 0.5
    return quant(a)


def felt(seed=2032):
    """steppe: plain grey-beige felt, matted fibres, faint darker patches where it is walked on"""
    rng = np.random.default_rng(seed)
    base = np.array([150, 128, 98], float)
    n = 0.55 * noise(rng, 10) + 0.3 * noise(rng, 3) + 0.15 * noise(rng, 0.7)
    fib = noise(rng, 0.5)
    a = base[None, None, :] * (1 + 0.10 * n[..., None] + 0.05 * fib[..., None])
    a[..., 2] *= 1 + 0.03 * noise(rng, 14)
    return quant(a, 16)


def floors():
    out = {
        "hellenic": from_sheet("raw6/ground_paving_hellenic.png", gain=0.8, lift=8, crop=0.62),
        "nilotic": from_sheet("raw5/ground_floor.png", gain=0.85, tint=(1.02, 1.0, 0.95), crop=0.62),
        "mesopotamian": from_sheet("raw6/ground_paving_nile.png", gain=0.85, tint=(0.95, 0.93, 0.92), crop=0.62),
        "forest": from_sheet("raw5/ground_floor.png", gain=0.8, tint=(0.80, 0.80, 0.78), crop=0.62),
        "norse": planks(),
        "steppe": felt(),
    }
    for s, im in out.items():
        assert im.size == (N, N), (s, im.size)
        im.save(os.path.join(HERE, "out2", s, "floor.png"))
    return out


# --- the village things --------------------------------------------------------------------------------
# raw3/village_decor.png (codex, 4x3 on magenta): cell index -> (name, width in metres)
DECOR = {10: ("campfire", 1.3), 7: ("drying_rack", 2.0)}


def decor():
    from scipy import ndimage
    im = Image.open(os.path.join(HERE, "raw3", "village_decor.png")).convert("RGB")
    a = np.array(im).astype(int)
    mag = (a[..., 0] > 150) & (a[..., 2] > 150) & (a[..., 1] < 110)
    H, W = mag.shape
    os.makedirs(os.path.join(HERE, "out3"), exist_ok=True)
    made = {}
    for k, (name, wm) in DECOR.items():
        r, c = divmod(k, 4)
        x0, x1, y0, y1 = c * W // 4, (c + 1) * W // 4, r * H // 3, (r + 1) * H // 3
        obj = ~mag[y0:y1, x0:x1]
        obj = ndimage.binary_opening(obj, iterations=1)
        lab, n = ndimage.label(ndimage.binary_closing(obj, iterations=6))
        sizes = ndimage.sum(obj, lab, range(1, n + 1))
        keep = np.isin(lab, [i + 1 for i, s in enumerate(sizes) if s > obj.size * 0.01]) & obj
        ys, xs = np.where(keep)
        bx0, bx1, by0, by1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
        rgb = a[y0 + by0:y0 + by1, x0 + bx0:x0 + bx1].astype(np.uint8)
        al = (keep[by0:by1, bx0:bx1] * 255).astype(np.uint8)
        t = Image.fromarray(np.dstack([rgb, al]), "RGBA")
        w = max(8, round(wm * PX))
        h = max(4, round(t.height * w / t.width))
        t = t.resize((w, h), Image.Resampling.BOX)
        ta = np.array(t)
        alpha = (ta[..., 3] > 140).astype(np.uint8) * 255
        q = Image.fromarray(ta[..., :3], "RGB").quantize(colors=24, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGB")
        t = Image.fromarray(np.dstack([np.array(q), alpha]), "RGBA")
        t.save(os.path.join(HERE, "out3", name + ".png"))
        made[name] = t.size
    return made


if __name__ == "__main__":
    fl = floors()
    print("floors", {s: im.size for s, im in fl.items()})
    print("decor", decor())
    sys.exit(0)
