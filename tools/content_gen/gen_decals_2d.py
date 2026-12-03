#!/usr/bin/env python3
"""LR-185: procedural decals for the buildings of the 2D client's 3D view: moss and dirt at a
wall's foot, drips under the eave, cracks, chips, climbing ivy, moss and dark tiles on roofs.
Out: content/sprites_2d/decals.png + decals.json (32 px per metre; the rules of where they go
are in the json and may be edited by hand: the generator keeps an existing file's rules).
python3 tools/content_gen/gen_decals_2d.py"""
import json, os, random
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "content", "sprites_2d")
PX = 32
MOSS = [(38, 58, 28), (56, 84, 36), (82, 112, 46), (118, 146, 62)]
IVY = [(30, 60, 30), (44, 88, 40), (70, 120, 52), (104, 150, 70)]
DIRT = [(46, 34, 22), (70, 52, 34), (96, 74, 48)]
DARK = (24, 18, 14)


def canvas(w, h):
    return Image.new("RGBA", (w, h), (0, 0, 0, 0))


def moss_foot(rng, w=32, h=20):
    im = canvas(w, h)
    p = im.load()
    top = [0.0] * w
    y = rng.uniform(4, 10)
    for x in range(w):
        y += rng.uniform(-1.6, 1.6)
        y = min(h - 2, max(0.5, y))
        edge = min(x, w - 1 - x)
        top[x] = y * min(1.0, edge / 5.0)   # it dies out to the sides, so pieces need not join
    for x in range(w):
        t = int(round(top[x]))
        for k in range(t):
            yy = h - 1 - k
            c = MOSS[0] if k == t - 1 and rng.random() < 0.6 else MOSS[min(3, 1 + (k * 3) // max(1, t)) if rng.random() < 0.8 else 1]
            p[x, yy] = c + (255,)
        if t > 2 and rng.random() < 0.22:   # a blade over the edge
            for k in range(rng.randint(1, 3)):
                if h - 1 - t - k >= 0:
                    p[x, h - 1 - t - k] = MOSS[rng.choice((2, 3))] + (255,)
    return im


def dirt_foot(rng, w=32, h=10):
    im = canvas(w, h)
    p = im.load()
    for x in range(w):
        edge = min(x, w - 1 - x)
        t = rng.uniform(2, h - 1) * min(1.0, edge / 6.0)
        for k in range(int(t)):
            if rng.random() < 1.0 - k / max(1.0, t) * 0.8:
                p[x, h - 1 - k] = DIRT[0 if k < 2 else rng.choice((0, 1))] + (150 if k > 1 else 200,)
    return im


def drip(rng, w=10, h=40):
    im = canvas(w, h)
    p = im.load()
    for _ in range(rng.randint(1, 3)):
        x = rng.randint(1, w - 2)
        ln = rng.randint(h // 3, h - 1)
        wd = rng.choice((1, 1, 2))
        for y in range(ln):
            if rng.random() < 0.08:
                x = min(w - 2, max(1, x + rng.choice((-1, 1))))
            fade = 1.0 - y / ln
            if rng.random() < 0.35 + 0.65 * fade:
                for k in range(wd if fade > 0.4 else 1):
                    p[min(w - 1, x + k), y] = DARK + (int(60 + 70 * fade),)
    return im


def crack(rng, w=20, h=28):
    im = canvas(w, h)
    p = im.load()
    x, y = rng.randint(4, w - 5), 0
    pts = []
    while y < h and 0 <= x < w:
        pts.append((x, y))
        r = rng.random()
        if r < 0.5:
            y += 1
        elif r < 0.75:
            x += rng.choice((-1, 1))
            y += 1
        else:
            x += rng.choice((-1, 1))
    for i, (cx, cy) in enumerate(pts):
        if 0 <= cx < w and 0 <= cy < h:
            p[cx, cy] = DARK + (210 if i < len(pts) * 0.7 else 130,)
    if len(pts) > 10:   # a branch
        bx, by = pts[len(pts) // 3]
        d = rng.choice((-1, 1))
        for k in range(rng.randint(3, 7)):
            bx += d
            by += rng.choice((0, 1))
            if 0 <= bx < w and 0 <= by < h:
                p[bx, by] = DARK + (170,)
    return im


def chip(rng, s=9):
    im = canvas(s, s)
    p = im.load()
    cx, cy, r = s / 2, s / 2, rng.uniform(2.0, 3.6)
    for y in range(s):
        for x in range(s):
            d = ((x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2) ** 0.5 + rng.uniform(-0.7, 0.7)
            if d < r:
                p[x, y] = DARK + (120 if y + 0.5 < cy else 70,)   # a shallow dent: its upper lip in shadow
            elif d < r + 1 and y + 0.5 > cy:
                p[x, y] = (255, 244, 220, 60)                      # the lower rim catches the light
    return im


def ivy(rng, w=24, h=58):
    im = canvas(w, h)
    p = im.load()
    x = w // 2
    top = rng.randint(h // 3, h - 4)
    for k in range(top):
        y = h - 1 - k
        if rng.random() < 0.3:
            x = min(w - 4, max(3, x + rng.choice((-1, 1))))
        p[x, y] = IVY[0] + (255,)
        if rng.random() < 0.5:   # a leaf: a small diamond to a side
            lx, ly = x + rng.choice((-3, -2, 2, 3)), y + rng.randint(-1, 1)
            c = IVY[rng.choice((1, 2, 2, 3))]
            for dx, dy in ((0, 0), (1, 0), (-1, 0), (0, 1), (0, -1)):
                if 0 <= lx + dx < w and 0 <= ly + dy < h:
                    p[lx + dx, ly + dy] = (IVY[3] if dy < 0 else c) + (255,)
            if 0 <= lx < w and ly + 2 < h and rng.random() < 0.5:
                p[lx, ly + 1] = IVY[0] + (255,)
    return im


def roof_moss(rng, s=16):
    im = canvas(s, s)
    p = im.load()
    for _ in range(rng.randint(2, 4)):
        cx, cy, r = rng.uniform(3, s - 3), rng.uniform(3, s - 3), rng.uniform(1.5, 3.5)
        for y in range(s):
            for x in range(s):
                edge = min(x, y, s - 1 - x, s - 1 - y)
                if ((x - cx) ** 2 + ((y - cy) * 1.4) ** 2) ** 0.5 + rng.uniform(-0.8, 0.8) < r and edge >= 1:
                    p[x, y] = MOSS[rng.choice((0, 1, 1, 2))] + (255,)
    return im


def roof_dark(rng, s=16):
    im = canvas(s, s)
    p = im.load()
    x0, y0, w, h = rng.randint(2, 7), rng.randint(2, 8), rng.randint(4, 7), rng.randint(4, 6)
    for y in range(y0, min(s - 1, y0 + h)):
        for x in range(x0, min(s - 1, x0 + w)):
            p[x, y] = DARK + (90 if (x + y) & 1 else 60,)
    return im


KINDS = [("moss_foot", moss_foot, 5), ("dirt_foot", dirt_foot, 3), ("drip", drip, 5), ("crack", crack, 5), ("chip", chip, 4),
         ("ivy", ivy, 4), ("roof_moss", roof_moss, 5), ("roof_dark", roof_dark, 3)]
RULES = {
    "_doc": "LR-185: процедурные декали построек (tools/game_2d/native/window2d.cpp). Атлас делает tools/content_gen/gen_decals_2d.py "
            "(px_per_m пикселей на метр), правила ниже правятся руками и подхватываются без пересборки. walls: на каждый метр стены, "
            "повёрнутой к зрителю, по зерну дома выпадает декаль: kind — вид (картинки <kind>0..n), at — где на стене (foot у земли, "
            "top под свесом, mid посередине), lift_m — отступ от земли или от верха стены (низ закрыт бортиком и травой, верх свесом крыши), chance — доля метров стены, north — добавка к доле на северной и западной (теневой) "
            "стороне, alpha — плотность. roofs: то же на полуметровую клетку ската (low — добавка у свеса). share — доля домов, "
            "которые вообще стареют (остальные чистые), так что дома разные.",
    "share": 0.8,
    "walls": [
        {"kind": "moss_foot", "at": "foot", "chance": 0.45, "north": 0.3, "alpha": 1.0, "lift_m": 0.1},
        {"kind": "dirt_foot", "at": "foot", "chance": 0.3, "north": 0.0, "alpha": 1.0, "lift_m": 0.1},
        {"kind": "drip", "at": "top", "chance": 0.35, "north": 0.15, "alpha": 0.9, "lift_m": 0.7},
        {"kind": "crack", "at": "mid", "chance": 0.16, "north": 0.0, "alpha": 0.8},
        {"kind": "chip", "at": "mid", "chance": 0.2, "north": 0.0, "alpha": 1.0},
        {"kind": "ivy", "at": "foot", "chance": 0.07, "north": 0.08, "alpha": 1.0, "lift_m": 0.1}],
    "roofs": [
        {"kind": "roof_moss", "chance": 0.035, "low": 0.1, "alpha": 1.0},
        {"kind": "roof_dark", "chance": 0.04, "low": 0.0, "alpha": 1.0}],
}


def main():
    rng = random.Random(185)
    items = []
    for name, fn, n in KINDS:
        for k in range(n):
            items.append((f"{name}{k}", fn(rng)))
    W, x, y, rh = 256, 1, 1, 0
    place = {}
    for name, im in items:
        if x + im.width + 1 > W:
            x, y, rh = 1, y + rh + 1, 0
        place[name] = (x, y)
        x += im.width + 1
        rh = max(rh, im.height)
    atlas = Image.new("RGBA", (W, y + rh + 1), (0, 0, 0, 0))
    sprites = {}
    for name, im in items:
        atlas.paste(im, place[name])
        sprites[name] = {"x": place[name][0], "y": place[name][1], "w": im.width, "h": im.height}
    atlas.save(os.path.join(OUT, "decals.png"))
    path = os.path.join(OUT, "decals.json")
    data = dict(RULES)
    if os.path.exists(path):   # the rules edited by hand stay
        with open(path, encoding="utf-8") as f:
            old = json.load(f)
        for k in ("share", "walls", "roofs"):
            if k in old:
                data[k] = old[k]
    data["image"] = "decals.png"
    data["px_per_m"] = PX
    data["sprites"] = sprites
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
    print("decals", atlas.size, len(sprites))


if __name__ == "__main__":
    main()
