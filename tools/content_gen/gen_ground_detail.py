"""LR-185: the detail maps of the painted terrain (content/sprites_2d/ground_detail.png + the "detail" block of
terrain_paint.json). A map is a tileable picture in tones of grey, 128 x 128 px for 8 m x 8 m; the painter adds it
to a material's tone (materials.<name>.detail, detail_k), so the land keeps its palette, its light and its borders
and gains a drawn surface. grass comes from the sheet drawn through codex (tools/content_gen/vibe_art/raw5), the
rest are made here. Run: python tools/content_gen/gen_ground_detail.py
"""
import json
import os

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SPR = os.path.join(ROOT, "content", "sprites_2d")
N = 128
rng = np.random.default_rng(185)


def tnoise(cells, seed):
    """tileable value noise, N x N, 0..1"""
    r = np.random.default_rng(seed)
    g = r.random((cells, cells))
    g = np.pad(g, ((0, 1), (0, 1)), mode="wrap")
    xs = np.arange(N) * cells / N
    i = xs.astype(int)
    f = xs - i
    f = f * f * (3 - 2 * f)
    a = g[i][:, i] * (1 - f)[None, :] + g[i][:, i + 1] * f[None, :]
    b = g[i + 1][:, i] * (1 - f)[None, :] + g[i + 1][:, i + 1] * f[None, :]
    return a * (1 - f)[:, None] + b * f[:, None]


def norm(a):
    lo, hi = np.percentile(a, 2), np.percentile(a, 98)
    return np.clip((a - lo) / max(1e-6, hi - lo), 0, 1)


def stamp(a, y, x, pat, v):
    for dy, row in enumerate(pat):
        for dx, c in enumerate(row):
            if c != " ":
                a[(y + dy) % N, (x + dx) % N] = v[c]


def codex(name):
    """a ground sheet drawn through codex (vibe_art/raw5/ground_<name>.png) as a grey tileable map, or None"""
    p = os.path.join(ROOT, "tools", "content_gen", "vibe_art", "raw5", f"ground_{name}.png")
    if not os.path.exists(p):
        return None
    im = Image.open(p).convert("L").resize((N, N), Image.Resampling.BOX)
    a = np.array(im).astype(float)
    # its edges run into each other: a short cross-fade both ways
    for ax in (0, 1):
        a = np.moveaxis(a, ax, 0)
        k = 6
        for i in range(k):
            t = (i + 1) / (k + 1) * 0.5
            lo, hi = a[i].copy(), a[N - 1 - i].copy()
            a[i] = lo * (1 - (0.5 - t)) + hi * (0.5 - t)
            a[N - 1 - i] = hi * (1 - (0.5 - t)) + lo * (0.5 - t)
        a = np.moveaxis(a, 0, ax)
    return norm(a)


def grass():
    return codex("grass")


def forest(g):
    a = g[::-1, ::-1] * 0.55 + tnoise(8, 3) * 0.3 + tnoise(32, 4) * 0.15
    a = norm(a)
    leaf = [" x ", "xXx", " x "]
    for _ in range(170):   # fallen leaves and twigs
        y, x = rng.integers(0, N, 2)
        if rng.random() < 0.7:
            stamp(a, y, x, leaf, {"x": 0.78, "X": 0.95} if rng.random() < 0.5 else {"x": 0.12, "X": 0.2})
        else:
            for i in range(rng.integers(3, 6)):
                a[(y + i // 2) % N, (x + i) % N] = 0.1
    return a


def rock():
    pts = rng.random((46, 2)) * N
    tone = rng.random(46)
    yy, xx = np.mgrid[0:N, 0:N]
    d1 = np.full((N, N), 1e9); d2 = np.full((N, N), 1e9); who = np.zeros((N, N), int)
    for k, (py, px) in enumerate(pts):
        for oy in (-N, 0, N):
            for ox in (-N, 0, N):
                d = np.abs(yy - py - oy) * 1.5 + np.abs(xx - px - ox) * 0.75 + np.hypot(yy - py - oy, xx - px - ox) * 0.4   # blocks lie flat
                near = d < d1
                d2 = np.where(near, d1, np.minimum(d2, d))
                who = np.where(near, k, who)
                d1 = np.where(near, d, d1)
    a = 0.5 + (tone[who] - 0.5) * 0.45 + (tnoise(16, 7) - 0.5) * 0.25
    crack = (d2 - d1) < 1.6
    a[crack] = 0.05
    lit = np.roll(crack, 1, axis=0) & ~crack   # the block's upper edge catches the light
    a[lit] = np.minimum(1.0, a[lit] + 0.3)
    return np.clip(a, 0, 1)


def earth():
    a = norm(tnoise(8, 11) * 0.5 + tnoise(32, 12) * 0.35 + tnoise(64, 13) * 0.15)
    a = 0.3 + a * 0.4
    peb = [" Hh ", "Hhhd", " dd "]
    for _ in range(90):
        y, x = rng.integers(0, N, 2)
        if rng.random() < 0.6:
            stamp(a, y, x, peb, {"H": 0.98, "h": 0.8, "d": 0.08})
        else:
            stamp(a, y, x, ["H", "d"], {"H": 0.9, "d": 0.1})
    return a


def sand():
    yy, xx = np.mgrid[0:N, 0:N]
    w = tnoise(4, 21) * 2.2
    a = 0.5 + 0.34 * np.sin((yy * 8 / N + w + np.sin(xx * 2 * np.pi * 2 / N) * 0.35) * 2 * np.pi)
    a = a * 0.75 + tnoise(32, 22) * 0.25
    for _ in range(40):
        y, x = rng.integers(0, N, 2)
        stamp(a, y, x, ["H", "d"], {"H": 0.95, "d": 0.15})
    return norm(a)


def snow():
    a = norm(tnoise(4, 31) * 0.6 + tnoise(10, 32) * 0.3 + tnoise(32, 33) * 0.1)
    a = 0.35 + a * 0.4
    for _ in range(60):
        y, x = rng.integers(0, N, 2)
        a[y, x] = 1.0
    return a


def marsh(g):
    a = g.T * 0.6 + tnoise(6, 41) * 0.4
    pool = tnoise(5, 42) > 0.66
    a = norm(a)
    a[pool] = a[pool] * 0.25
    return a


def main():
    g = grass()
    maps = {"grass": g, "meadow": norm(g[:, ::-1] * 0.8 + tnoise(6, 2) * 0.2), "forest": forest(g), "marsh": marsh(g),
            "rock": rock(), "earth": earth(), "sand": sand(), "snow": snow()}
    # LR-185: the sheets codex drew take the place of the made ones (soil: ground_dirt, earth: the earth cliff's face)
    for name, sheet in (("meadow", "meadow"), ("forest", "forest"), ("marsh", "marsh"), ("rock", "rock"), ("sand", "sand"),
                        ("snow", "snow"), ("soil", "dirt"), ("earth", "cliff_face")):
        c = codex(sheet)
        if c is not None:
            maps[name] = c
    names = list(maps)
    im = Image.new("L", (N * len(names), N))
    tiles = {}
    for k, n in enumerate(names):
        im.paste(Image.fromarray((np.clip(maps[n], 0, 1) * 255).astype(np.uint8), "L"), (k * N, 0))
        tiles[n] = {"x": k * N, "y": 0, "w": N, "h": N}
    im.save(os.path.join(SPR, "ground_detail.png"))
    p = os.path.join(SPR, "terrain_paint.json")
    d = json.load(open(p, encoding="utf-8"))
    d["px_per_m"] = 16
    d["detail"] = {"image": "ground_detail.png", "px_per_m": 16, "tiles": tiles}
    K = {"grass": 0.42, "meadow": 0.42, "forest": 0.4, "marsh": 0.4, "sand": 0.3, "soil": 0.34, "earth": 0.3, "rock": 0.36, "snow": 0.2}
    for name, m in d["materials"].items():
        if name in K:
            m["detail"] = name if name in tiles else "earth"
            m["detail_k"] = K[name]
            m["speck"] = 0.0
            m["fine"] = round(min(m.get("fine", 0.2), 0.12), 3)
    if "LR-185" not in d["_doc"]:
        d["_doc"] += (" LR-185: detail — рисованная поверхность: image с плитками в тонах серого (tiles, px_per_m пикселей на метр, плитка повторяется),"
                      " у материала detail — имя плитки, detail_k — насколько она сдвигает тон. Плитки делает tools/content_gen/gen_ground_detail.py"
                      " (трава из листа codex, остальное генерируется).")
    with open(p, "w", encoding="utf-8") as f:
        json.dump(d, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("ground_detail", im.size, names)


if __name__ == "__main__":
    main()
