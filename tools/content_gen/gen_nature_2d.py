# LR-179: the upright nature of the 3D view: trees, bushes, rocks, grass and flowers as
# side-view pixel sprites (three tones and a coloured outline), and the rules that scatter
# them over the ground. Writes content/sprites_2d/nature2d.json:
#   sprites  name -> rows of palette letters (sprites.json "pal"), a square grid with the
#            thing standing on the middle of its bottom row ('.' clear);
#   scatter  what grows on which ground and how thick (read by window2d.cpp);
#   tall     the upright sprites of the sim's things by object type (variants by id).
# Edit here and rerun:  python tools/content_gen/gen_nature_2d.py
import json
import math
import os
import random

HERE = os.path.dirname(os.path.abspath(__file__))


class Canvas:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.g = [["."] * w for _ in range(h)]

    def put(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.g[y][x] = c

    def get(self, x, y):
        return self.g[y][x] if 0 <= x < self.w and 0 <= y < self.h else "."

    def blob(self, ells, tones, outline, rnd, clumps=0.10, light=(-0.7, -0.9)):
        """a lump made of ellipses (cx, cy, rx, ry): dark, mid, light tones by the surface's
        lean to the light, clumps of the neighbour tone for texture, an outline round it"""
        dark, mid, lite = tones
        inside = {}
        for y in range(self.h):
            for x in range(self.w):
                best = None
                for cx, cy, rx, ry in ells:
                    u, v = (x + 0.5 - cx) / rx, (y + 0.5 - cy) / ry
                    d = u * u + v * v
                    if d <= 1.0 and (best is None or d < best[0]):
                        best = (d, u, v)
                if best:
                    inside[(x, y)] = best
        # leaf clumps: seeds that pull their neighbourhood a tone up or down
        seeds = [(rnd.uniform(0, self.w), rnd.uniform(0, self.h), rnd.uniform(1.2, 2.6), rnd.choice((-1, 1)))
                 for _ in range(int(len(inside) * clumps / 4) + 1)]
        for (x, y), (d, u, v) in inside.items():
            edge = any((x + dx, y + dy) not in inside for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))
            if edge:
                self.put(x, y, outline)
                continue
            s = u * light[0] + v * light[1]
            for sx, sy, sr, sg in seeds:
                if (x - sx) ** 2 + ((y - sy) * 1.3) ** 2 < sr * sr:
                    s += 0.45 * sg
            self.put(x, y, lite if s > 0.5 else dark if s < -0.25 else mid)

    def rect(self, x0, y0, x1, y1, tones, outline):
        dark, mid, lite = tones
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                e = x in (x0, x1) and x1 - x0 >= 3
                self.put(x, y, outline if e else lite if x <= x0 + 1 else dark if x >= x1 - 1 else mid)

    def rows_square(self):
        """crop to the drawing, then pad to a square with the foot on the bottom middle"""
        xs = [x for y in range(self.h) for x in range(self.w) if self.g[y][x] != "."]
        ys = [y for y in range(self.h) for x in range(self.w) if self.g[y][x] != "."]
        x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
        w, h = x1 - x0 + 1, y1 - y0 + 1
        n = max(w, h)
        n += n % 2
        out = [["."] * n for _ in range(n)]
        ox, oy = (n - w) // 2, n - h
        for y in range(h):
            for x in range(w):
                out[oy + y][ox + x] = self.g[y0 + y][x0 + x]
        return ["".join(r) for r in out]


LEAF = ("D", "G", "l")          # deciduous
LEAF_DARK = ("K", "D", "G")     # old oak, cypress
PINE = ("K", "D", "G")
OLIVE = ("A", "a", "m")         # silver-green leaves
TRUNK = ("N", "n", "e")
ROCK = ("M", "W", "m")
SNOWROCK = ("W", "m", "w")


def trunk(c, cx, top, bottom, half, tones=TRUNK, roots=True):
    for y in range(top, bottom + 1):
        k = half + (1 if y > bottom - 3 else 0)
        for x in range(cx - k, cx + k + 1):
            c.put(x, y, "P" if x in (cx - k, cx + k) else tones[2] if x < cx else tones[0] if x > cx else tones[1])
    if roots:
        c.put(cx - half - 2, bottom, "P")
        c.put(cx + half + 2, bottom, "P")


def oak(seed, w=52, h=64, tones=LEAF, fruit=None):
    r = random.Random(seed)
    c = Canvas(w, h)
    cx = w // 2
    crown_h = int(h * 0.80)
    trunk(c, cx, crown_h - 12, h - 1, 2 if w < 60 else 3)
    # boughs
    for dx in (-1, 1):
        for k in range(6):
            c.put(cx + dx * (2 + k), crown_h - 4 - k, "N")
    ells = [(cx, crown_h * 0.50, w * 0.38, crown_h * 0.44)]
    for _ in range(6):
        a = r.uniform(0, math.tau)
        ells.append((cx + math.cos(a) * w * 0.27, crown_h * 0.52 + math.sin(a) * crown_h * 0.26,
                     r.uniform(w * 0.16, w * 0.24), r.uniform(crown_h * 0.14, crown_h * 0.22)))
    c.blob(ells, tones, "K", r, clumps=0.16)
    if fruit:
        for _ in range(9):
            x, y = int(r.uniform(w * 0.2, w * 0.8)), int(r.uniform(crown_h * 0.2, crown_h * 0.85))
            if c.get(x, y) in tones and c.get(x + 1, y) in tones:
                c.put(x, y, fruit)
                c.put(x + 1, y, fruit)
                c.put(x, y + 1, "R" if fruit == "r" else fruit)
    return c.rows_square()


def pine(seed, w=36, h=76):
    r = random.Random(seed)
    c = Canvas(w, h)
    cx = w // 2
    trunk(c, cx, h - 12, h - 1, 1, roots=False)
    tiers = 5
    for t in range(tiers):
        top = 2 + t * (h - 20) / tiers
        hh = (h - 14) / tiers * 1.45
        half = 5 + (t + 1) * (w / 2 - 6) / tiers
        ells = []
        for y in range(int(hh)):
            k = y / hh
            ells.append((cx + r.uniform(-0.6, 0.6), top + y, max(1.5, half * k + 1.0), 1.4))
        c.blob(ells, PINE, "K", r, clumps=0.2, light=(-0.8, -0.3))
    return c.rows_square()


def cypress(seed, w=18, h=66):
    r = random.Random(seed)
    c = Canvas(w, h)
    trunk(c, w // 2, h - 7, h - 1, 1, roots=False)
    c.blob([(w / 2, h * 0.46, w * 0.42, h * 0.46), (w / 2, h * 0.62, w * 0.47, h * 0.28)], LEAF_DARK, "K", r, clumps=0.22, light=(-0.9, -0.2))
    return c.rows_square()


def olive(seed, w=46, h=44):
    r = random.Random(seed)
    c = Canvas(w, h)
    cx = w // 2
    trunk(c, cx, h - 16, h - 1, 2, tones=("P", "p", "e"))
    for k in range(8):   # a gnarled lean
        c.put(cx - 3 - k // 2, h - 16 - k, "p")
        c.put(cx + 3 + k // 2, h - 15 - k, "P")
    c.blob([(cx - 9, h * 0.30, 11, 8), (cx + 9, h * 0.27, 12, 8), (cx, h * 0.40, 15, 7), (cx - 2, h * 0.18, 9, 6)], OLIVE, "q", r, clumps=0.2)
    return c.rows_square()


def bush(seed, w=22, h=15, tones=LEAF, berries=None):
    r = random.Random(seed)
    c = Canvas(w, h)
    c.blob([(w / 2, h * 0.6, w * 0.42, h * 0.38), (w * 0.3, h * 0.66, w * 0.24, h * 0.3), (w * 0.72, h * 0.64, w * 0.24, h * 0.32),
            (w * 0.5, h * 0.4, w * 0.26, h * 0.3)], tones, "K", r, clumps=0.2)
    if berries:
        for _ in range(6):
            x, y = r.randrange(3, w - 3), r.randrange(3, h - 3)
            if c.get(x, y) in tones:
                c.put(x, y, berries)
    return c.rows_square()


def rock(seed, w=12, h=8, tones=ROCK, moss=False):
    r = random.Random(seed)
    c = Canvas(w, h)
    ells = [(w / 2, h * 0.58, w * 0.46, h * 0.42)]
    if w > 16:
        ells += [(w * 0.3, h * 0.66, w * 0.26, h * 0.32), (w * 0.66, h * 0.5, w * 0.3, h * 0.44)]
    c.blob(ells, tones, "x", r, clumps=0.06, light=(-0.6, -1.0))
    if w > 16:   # a crack and the lit top edge
        x = r.randrange(w // 3, 2 * w // 3)
        for k in range(h // 3):
            c.put(x + k // 2, h // 2 + k, "x")
    if moss:
        for x in range(2, w - 2):
            if c.get(x, 1) != "." or c.get(x, 2) != ".":
                if r.random() < 0.6:
                    y = next(y for y in range(h) if c.get(x, y) != ".")
                    c.put(x, y + 1, "G")
    return c.rows_square()


def pebbles(seed):
    r = random.Random(seed)
    c = Canvas(12, 5)
    for cx in (2, 6, 9):
        y = r.randrange(2, 4)
        c.put(cx, y, "m")
        c.put(cx + 1, y, "W")
        c.put(cx, y + 1, "M")
        c.put(cx + 1, y + 1, "x")
    return c.rows_square()


def tuft(seed, light="l", dark="D", h=6):
    r = random.Random(seed)
    c = Canvas(9, h)
    for x in range(1, 8):
        top = r.randrange(0, h - 2)
        lean = r.choice((-1, 0, 0, 1))
        for y in range(top, h):
            c.put(x + (lean if y < top + 2 else 0), y, light if y < top + (h - top) // 2 else dark)
    return c.rows_square()


def flowers(seed, petal="y"):
    r = random.Random(seed)
    c = Canvas(10, 8)
    for x in (2, 5, 8):
        top = r.randrange(1, 4)
        for y in range(top + 1, 8):
            c.put(x, y, "D" if y % 2 else "G")
        c.put(x, top, petal)
        c.put(x - 1, top, petal)
        c.put(x, top - 1, petal)
        c.put(x + 1, top, petal)
        c.put(x, top, "y" if petal != "y" else "o")
    return c.rows_square()


def fern(seed):
    r = random.Random(seed)
    c = Canvas(14, 9)
    for dx in (-1, 1):
        for k in range(6):
            x, y = 7 + dx * k, 8 - int(k * 1.1) + (k * k) // 9
            c.put(x, y, "G")
            c.put(x, y - 1, "l" if k % 2 else "G")
            c.put(x, y + 1, "D")
    c.put(7, 8, "K")
    c.put(7, 6, "l")
    c.put(7, 5, "G")
    return c.rows_square()


def reed(seed):
    r = random.Random(seed)
    c = Canvas(9, 18)
    for x in (1, 3, 5, 7):
        top = r.randrange(0, 6)
        for y in range(top, 18):
            c.put(x + (1 if y < top + 3 and x % 4 == 1 else 0), y, "T" if y > 12 else "G" if (x + y) % 3 else "l")
        if r.random() < 0.6:
            for y in range(top, top + 4):
                c.put(x, y, "n")
    return c.rows_square()


def dry_shrub(seed):
    r = random.Random(seed)
    c = Canvas(14, 10)
    for _ in range(9):
        x, y = 7, 9
        dx = r.uniform(-1, 1)
        for k in range(r.randrange(4, 9)):
            x += dx + r.uniform(-0.4, 0.4)
            y -= 1
            c.put(int(x), int(y), "T" if k > 2 else "p")
    return c.rows_square()


def stump(seed):
    c = Canvas(12, 9)
    c.rect(2, 3, 9, 8, TRUNK, "P")
    for x in range(2, 10):
        c.put(x, 2, "t" if x % 3 else "e")
        c.put(x, 3, "e")
    c.put(1, 8, "P")
    c.put(10, 8, "P")
    return c.rows_square()


S = {}
for i in range(3):
    S[f"up_oak{i + 1}"] = oak(11 + i, 48 + i * 6, 60 + i * 6)
S["up_oak_old1"] = oak(21, 66, 82, tones=LEAF_DARK)
S["up_oak_old2"] = oak(22, 60, 76, tones=LEAF_DARK)
S["up_apple1"] = oak(31, 42, 50, fruit="r")
S["up_apple2"] = oak(32, 44, 52, fruit="r")
S["up_sapling"] = oak(41, 22, 30)
for i in range(3):
    S[f"up_pine{i + 1}"] = pine(51 + i, 32 + i * 4, 68 + i * 8)
S["up_cypress1"] = cypress(61)
S["up_cypress2"] = cypress(62, 16, 54)
S["up_olive1"] = olive(71)
S["up_olive2"] = olive(72, 40, 40)
S["up_bush1"] = bush(81)
S["up_bush2"] = bush(82, 18, 13)
S["up_bush_berry"] = bush(83, 22, 15, berries="r")
S["up_hazel"] = bush(84, 30, 24, tones=LEAF_DARK)
S["up_bush_dry"] = bush(85, 18, 12, tones=("T", "t", "H"))
for i in range(3):
    S[f"up_rock{i + 1}"] = rock(91 + i, 9 + i * 3, 6 + i * 2)
S["up_rock_moss"] = rock(95, 14, 10, moss=True)
S["up_boulder1"] = rock(101, 26, 18)
S["up_boulder2"] = rock(102, 34, 24, moss=True)
S["up_boulder3"] = rock(103, 22, 20)
S["up_crag"] = rock(104, 30, 40)
S["up_rock_snow"] = rock(105, 16, 11, tones=SNOWROCK)
S["up_pebbles1"] = pebbles(111)
S["up_pebbles2"] = pebbles(112)
for i in range(3):
    S[f"up_tuft{i + 1}"] = tuft(121 + i)
S["up_tuft_tall"] = tuft(125, h=10)
S["up_tuft_dry"] = tuft(126, light="t", dark="T")
S["up_tuft_dark"] = tuft(127, light="G", dark="K")
S["up_flowers_y"] = flowers(131, "y")
S["up_flowers_w"] = flowers(132, "w")
S["up_flowers_r"] = flowers(133, "r")
S["up_flowers_v"] = flowers(134, "v")
S["up_fern1"] = fern(141)
S["up_reed1"] = reed(151)
S["up_reed2"] = reed(152)
S["up_shrub_dry"] = dry_shrub(161)
S["up_stump"] = stump(171)

# n: how many in 1000 cells of that ground; each cell takes at most one. pick: the sprites
# (one by the cell's hash). clump: 0..1, how much the thing gathers in patches (noise of
# clump_m metres); big: it hides a walker (drawn in the depth order with the trees' shadow).
SCATTER = {
    "_doc": "LR-179: россыпь по земле в 3D-виде (window2d.cpp scatterChunk). Для каждой земли список: pick — спрайты (один по хэшу клетки), n — сколько штук на 1000 клеток этой земли, clump 0..1 — насколько собирается пятнами (шум масштаба clump_m метров), slope_min/slope_max — только на склонах круче/положе (метров на метр), shadow — отбрасывает тень как дерево. Клетки дорог, полей, полов, воды и рядом с постройками (clear_m метров от стен и вещей) пустые. seed меняет весь расклад.",
    "seed": 1,
    "clump_m": 22.0,
    "clear_m": 2.0,
    "ground": {
        "grass": [
            {"pick": ["up_tuft1", "up_tuft2", "up_tuft3"], "n": 90, "clump": 0.5},
            {"pick": ["up_tuft_tall"], "n": 22, "clump": 0.8},
            {"pick": ["up_flowers_y", "up_flowers_w", "up_flowers_r"], "n": 16, "clump": 0.9},
            {"pick": ["up_bush1", "up_bush2"], "n": 7, "clump": 0.7},
            {"pick": ["up_rock1", "up_rock2", "up_pebbles1"], "n": 6, "clump": 0.3},
            {"pick": ["up_olive1", "up_olive2", "up_cypress1", "up_cypress2", "up_oak1"], "n": 3, "clump": 0.85, "shadow": True},
            {"pick": ["up_boulder1", "up_boulder3"], "n": 1.2, "clump": 0.4, "slope_min": 0.12}
        ],
        "meadow": [
            {"pick": ["up_tuft1", "up_tuft2", "up_tuft3", "up_tuft_tall"], "n": 130, "clump": 0.5},
            {"pick": ["up_flowers_y", "up_flowers_w", "up_flowers_r", "up_flowers_v"], "n": 45, "clump": 0.9},
            {"pick": ["up_bush1", "up_bush_berry"], "n": 4, "clump": 0.7},
            {"pick": ["up_rock1", "up_pebbles2"], "n": 3, "clump": 0.3}
        ],
        "forest": [
            {"pick": ["up_oak1", "up_oak2", "up_oak3", "up_oak_old1", "up_oak_old2", "up_pine1", "up_pine2"], "n": 55, "clump": 0.6, "shadow": True},
            {"pick": ["up_sapling", "up_hazel"], "n": 16, "clump": 0.6, "shadow": True},
            {"pick": ["up_fern1", "up_tuft_dark"], "n": 110, "clump": 0.5},
            {"pick": ["up_bush1", "up_bush2", "up_bush_berry"], "n": 22, "clump": 0.6},
            {"pick": ["up_rock_moss", "up_stump", "up_rock2"], "n": 7, "clump": 0.3},
            {"pick": ["up_boulder2"], "n": 1.5, "clump": 0.3}
        ],
        "marsh": [
            {"pick": ["up_reed1", "up_reed2"], "n": 120, "clump": 0.85},
            {"pick": ["up_tuft_dark", "up_tuft_tall"], "n": 70, "clump": 0.5},
            {"pick": ["up_bush2"], "n": 5, "clump": 0.6}
        ],
        "sand": [
            {"pick": ["up_pebbles1", "up_pebbles2", "up_rock1"], "n": 14, "clump": 0.4},
            {"pick": ["up_tuft_dry", "up_shrub_dry"], "n": 14, "clump": 0.8},
            {"pick": ["up_reed1"], "n": 8, "clump": 0.9}
        ],
        "dirt": [
            {"pick": ["up_pebbles1", "up_pebbles2"], "n": 10, "clump": 0.3},
            {"pick": ["up_tuft_dry"], "n": 12, "clump": 0.6}
        ],
        "rock": [
            {"pick": ["up_rock1", "up_rock2", "up_rock3", "up_pebbles1", "up_pebbles2"], "n": 70, "clump": 0.4},
            {"pick": ["up_boulder1", "up_boulder2", "up_boulder3"], "n": 20, "clump": 0.5, "shadow": True},
            {"pick": ["up_crag"], "n": 5, "clump": 0.7, "slope_min": 0.5, "shadow": True},
            {"pick": ["up_pine1", "up_pine2", "up_pine3"], "n": 6, "clump": 0.8, "slope_max": 0.9, "shadow": True},
            {"pick": ["up_tuft_dry", "up_bush_dry", "up_shrub_dry"], "n": 24, "clump": 0.7}
        ],
        "snow": [
            {"pick": ["up_rock_snow"], "n": 22, "clump": 0.5},
            {"pick": ["up_boulder3", "up_crag"], "n": 5, "clump": 0.5, "shadow": True}
        ]
    }
}

# the sim's things upright: object type -> sprites (one by the thing's id)
TALL = {
    "tree": ["up_oak1", "up_oak2", "up_oak3"],
    "pine_tree": ["up_pine1", "up_pine2", "up_pine3"],
    "fruit_tree": ["up_apple1", "up_apple2"],
    "oak_grove": ["up_oak_old1", "up_oak_old2"],
    "berry_bush": ["up_bush_berry"],
    "hazel_thicket": ["up_hazel"],
}

out = {
    "_doc": "LR-179: природа 3D-вида стоячими спрайтами (вид сбоку, 3 тона и цветной контур; буквы палитры sprites.json, 16 px = 1 м, квадратная сетка, предмет стоит на середине нижней строки). sprites — картинки, tall — какими спрайтами стоят вещи сима по типу объекта (вариант по id), scatter — россыпь по земле. Сгенерировано tools/content_gen/gen_nature_2d.py: правьте там и перезапустите.",
    "tall": TALL,
    "scatter": SCATTER,
    "sprites": {k: v for k, v in sorted(S.items())},
}
path = os.path.join(HERE, "..", "..", "content", "sprites_2d", "nature2d.json")
with open(path, "w", encoding="utf-8") as f:
    json.dump(out, f, ensure_ascii=False, indent=0)
    f.write("\n")
print("wrote", os.path.normpath(path), len(S), "sprites")
