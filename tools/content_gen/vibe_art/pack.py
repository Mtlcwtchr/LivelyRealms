#!/usr/bin/env python3
"""LR-182: packs the cut sprites (out/, out2/) into the game's atlases:
  content/sprites_2d/build_mats.png/.json   walls, roofs, doors, windows, floors by the belt's set
  content/sprites_2d/furniture2d.png/.json  furniture and household things by the set
The legacy materials of gen_build_mats_2d.py stay in as the fallback (scaled to 32 px per metre).
Run after slice.py and slice2.py:   python3 tools/content_gen/vibe_art/pack.py"""
import json, os, subprocess, sys
import numpy as np
from PIL import Image
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import weather  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
SPR = os.path.join(ROOT, "content", "sprites_2d")
PX = 32
SETS = ["hellenic", "nilotic", "mesopotamian", "forest", "norse", "steppe"]
# a culture's build_style -> the set
STYLE_SETS = {"hellenic": "hellenic", "labyrinth": "hellenic", "cyclopean": "hellenic", "grove": "hellenic", "nilotic": "nilotic",
              "mesopotamian": "mesopotamian", "sylvan": "forest", "celtic": "forest", "slavic": "forest", "cave": "forest", "lair": "forest",
              "norse": "norse", "dwarven": "norse", "steppe": "steppe", "default": "forest"}
# the set's walls: a base material (what the piece is made of) -> wall a/b/c; how the 2 m picture grows to the 3 m panel
# (t: its top half again above, b: its bottom half again below, m: the middle shared); the roof of a house of this wall
WALLS = {
    "hellenic": {"a": ("t", "roof_a"), "b": ("m", "roof_a"), "c": ("m", "roof_a"), "of": {"log": "a", "plank": "a", "daub": "a", "stone": "b", "brick": "c"}},
    "nilotic": {"a": ("m", "roof_a"), "b": ("m", "roof_b"), "c": ("m", "roof_a"), "of": {"log": "a", "plank": "a", "daub": "a", "stone": "c", "brick": "b"}},
    "mesopotamian": {"a": ("t", "roof_a"), "b": ("m", "roof_b"), "c": ("m", "roof_a"), "of": {"log": "a", "plank": "a", "daub": "a", "stone": "c", "brick": "b"}},
    "forest": {"a": ("m", "roof_a"), "b": ("m", "roof_a"), "c": ("m", "roof_b"), "of": {"log": "a", "plank": "a", "daub": "b", "stone": "c", "brick": "c"}},
    "norse": {"a": ("m", "roof_b"), "b": ("t", "roof_a"), "c": ("m", "roof_b"), "of": {"log": "c", "plank": "a", "daub": "b", "stone": "b", "brick": "b"}},
    "steppe": {"a": ("t", "roof_a"), "b": ("m", "roof_b"), "c": ("t", "roof_a"), "of": {"log": "a", "plank": "a", "daub": "c", "stone": "a", "brick": "a"}},
}
# LR-184: the posts of a porch by the belt (marble, painted sandstone, palm trunk, timber)
COLUMNS = {"hellenic": "#e6dccb", "nilotic": "#d8b684", "mesopotamian": "#b07e4a", "forest": "#7a5230", "norse": "#6b4a2c", "steppe": "#8a6238"}
FINIALS = {"hellenic": "knob", "nilotic": "none", "mesopotamian": "none", "forest": "cross", "norse": "cross", "steppe": "knob"}   # LR-185: what crowns the ridge's ends
OUT3 = ["campfire", "drying_rack"]   # LR-203: out3/<name>.png (floors.py)
CURBS = {"hellenic": "#cfc6b4", "nilotic": "#c4a274", "mesopotamian": "#9c6e44", "forest": "#8a8478", "norse": "#7c7a76", "steppe": "#948a78"}   # LR-185: the stone border round the floors
# an object type -> the generic thing and the set's own (the index in <set>_furniture)
G = "generic"
FURN = {
    "bed": {G: "bed", "hellenic": 0, "nilotic": 0, "mesopotamian": 0, "forest": 0, "norse": 0, "steppe": 0},
    "table": {G: "table", "hellenic": 3, "nilotic": 3, "mesopotamian": 2, "forest": 2, "norse": 2, "steppe": 1},
    "table_bench": {G: "table", "hellenic": 3, "nilotic": 3, "mesopotamian": 2, "forest": 2, "norse": 2, "steppe": 1},
    "bench": {G: "bench", "hellenic": 1, "nilotic": 1, "mesopotamian": 1, "forest": 1, "norse": 1},
    "chest": {G: "chest", "hellenic": 4, "nilotic": 4, "mesopotamian": 3, "forest": 3, "norse": 3, "steppe": 2},
    "storage": {G: "crate", "hellenic": 4, "nilotic": 4, "mesopotamian": 3, "forest": 3, "norse": 3, "steppe": 7},
    "storage_jar": {G: "amphorae", "hellenic": 5, "nilotic": 5, "mesopotamian": 4, "steppe": 7},
    "sack": {G: "basket", "nilotic": 8, "steppe": 7},
    "ale_barrel": {G: "barrel", "hellenic": 6, "nilotic": 5, "mesopotamian": 11, "forest": 6, "norse": 6, "steppe": 4},
    "barrel_stand": {G: "barrel", "hellenic": 6, "nilotic": 5, "mesopotamian": 11, "forest": 6, "norse": 6, "steppe": 4},
    "barrel": {G: "barrel", "hellenic": 6, "nilotic": 5, "mesopotamian": 11, "forest": 6, "norse": 6, "steppe": 4},
    "brewing_vat": {G: "barrel", "hellenic": 10, "mesopotamian": 11, "forest": 6, "steppe": 9},
    "cook_pot": {G: "cauldron", "forest": 5, "norse": 5, "steppe": 3},
    "hearth": {G: "brazier", "hellenic": 7, "nilotic": 9, "mesopotamian": 8, "forest": 4, "norse": 4, "steppe": 3},
    "common_oven": {G: "oven", "mesopotamian": 5, "forest": 4},
    "oven": {G: "oven", "mesopotamian": 5, "forest": 4},
    "forge": {G: "forge"}, "furnace": {G: "forge"}, "anvil": {G: "anvil"}, "well": {G: "well"}, "hay": {G: "haystack"},
    "workbench": {G: "workbench"},
    "campfire": {G: "campfire"}, "drying_rack": {G: "drying_rack"},   # LR-203: out3 (floors.py), they were the old 16 px icons
    "quern": {"nilotic": 6, "forest": 10},
    "mortar": {"forest": 9},
    "shrine": {"hellenic": 9, "nilotic": 10, "mesopotamian": 9, "forest": 11, "steppe": 10},
    "loom_frame": {G: "loom", "hellenic": 8, "nilotic": 7, "mesopotamian": 7, "forest": 8, "norse": 7},
    "weaving_frame": {G: "loom", "hellenic": 8, "nilotic": 7, "mesopotamian": 7, "forest": 8, "norse": 7},
}


def load(*p):
    return Image.open(os.path.join(HERE, *p)).convert("RGBA")


def panel(t, mode):
    """the 2 m x 2 m wall picture grown to the 2 m x 3 m panel: a half more of its own rows above
    (mode t: the plinth stays below), below (b) or in the middle (m). LR-184: the cut is where the
    rows run on best (a course onto a course), not at a fixed half."""
    w, h = t.size
    a = np.array(t.convert("RGB")).astype(float)
    k, add = 6, h // 2

    def cost(i, j):   # rows i.. after rows ..j: how alike they are to the picture's own run
        return sum(np.abs(a[i + d] - a[j + d]).mean() for d in range(k) if i + d < h and j + d < h)

    out = Image.new("RGBA", (w, h + add))
    if mode == "t":   # rows [d-add, d) above, then the whole: row d-1 runs into row 0
        d = min(range(add, h - k), key=lambda d: cost(d, 0) + abs(d - add) * 0.02)
        out.paste(t.crop((0, d - add, w, d)), (0, 0))
        out.paste(t, (0, add))
    elif mode == "b":   # the whole, then rows [e, e+add): rows before e are like the last rows
        e = min(range(k, h - add + 1), key=lambda e: cost(e - k, h - k))
        out.paste(t, (0, 0))
        out.paste(t.crop((0, e, w, e + add)), (0, h))
    else:   # rows [0, c), then rows [c-add, h): row c-1 runs into row c-add
        c = min(range(add + k, h - k), key=lambda c: cost(c, c - add) + abs(c - h * 3 // 4) * 0.02)
        out.paste(t.crop((0, 0, w, c)), (0, 0))
        out.paste(t.crop((0, c - add, w, h)), (0, c))
    return out


def twice_down(t):
    out = Image.new("RGBA", (t.width, t.height * 2))
    out.paste(t, (0, 0))
    out.paste(t, (0, t.height))
    return out


def curb_strip(hexc, seed):
    """LR-185: the stone border's picture, 2 m long: the upper 10 rows its top (blocks with joints, a lit
    outer lip), the lower 6 its face turned to the viewer (darker, a shadow under the lip, the foot in shade)"""
    rng = np.random.default_rng(seed)
    base = np.array([int(hexc[i:i + 2], 16) for i in (1, 3, 5)], float)
    w, h = 64, 16
    a = np.zeros((h, w, 3))
    x = 0
    while x < w:   # blocks of their own length and tone
        bw = int(rng.integers(11, 22))
        if w - x - bw < 8:
            bw = w - x
        tone = rng.uniform(0.9, 1.06)
        warm = rng.uniform(-5, 5)
        for yy in range(h):
            for xx in range(x, x + bw):
                k = tone * (1.0 if yy < 10 else 0.7)
                if yy == 9:
                    k = tone * 1.14            # the lip catches the light
                elif yy == 10:
                    k = tone * 0.56            # and shades the face under it
                elif yy == 15:
                    k = tone * 0.5
                if xx == x + bw - 1 or (yy == 0 and xx % 2 == 0):
                    k *= 0.66                  # the joint; the inner edge under the wall
                elif xx == x:
                    k *= 1.07
                a[yy, xx] = (base + np.array([warm, warm * 0.5, -warm])) * k
        for _ in range(int(bw * 0.9)):         # pits and grain
            px, py = int(rng.integers(x, x + bw)), int(rng.integers(0, h))
            a[py, px] *= rng.choice((0.86, 0.9, 1.08))
        if rng.random() < 0.5:                 # a chipped corner on the lip
            cx = x + int(rng.integers(1, max(2, bw - 2)))
            a[9, cx:cx + 2] *= 0.72
            a[10, cx:cx + 2] *= 1.25
        x += bw
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB").convert("RGBA")


# LR-185: codex's narrow strips (raw6/trim_<name>.png: one seamless band on magenta)
TRIM_CURB = {"hellenic": "kerb_stone", "nilotic": "kerb_brick", "mesopotamian": "kerb_brick", "forest": "kerb_stone", "norse": "kerb_stone", "steppe": "kerb_stone"}
TRIM_CURB_TINT = {"forest", "norse", "steppe"}   # the hellenic limestone darkened to the belt's own stone



def trim_band(name):
    """the band of a codex strip, magenta made clear: an RGBA crop of the rows the band fills"""
    p = os.path.join(HERE, "raw6", f"trim_{name}.png")
    if not os.path.exists(p):
        return None
    a = np.array(Image.open(p).convert("RGB")).astype(int)
    mag = (a[..., 0] > 170) & (a[..., 2] > 170) & (a[..., 1] < 110) & (np.abs(a[..., 0] - a[..., 2]) < 70)
    rows = np.where((~mag).mean(1) > 0.35)[0]
    if not len(rows):
        return None
    y0, y1 = rows.min(), rows.max() + 1
    rgba = np.dstack([a[y0:y1], np.where(mag[y0:y1], 0, 255)]).astype(np.uint8)
    return Image.fromarray(rgba, "RGBA")


def trim_strip(band, w, h):
    """the band at h rows, repeated a whole number of times over w (so it still runs on seamlessly)"""
    k = max(1, round(w / max(1.0, h * band.width / band.height)))
    one = band.resize((w // k, h), Image.Resampling.BOX)
    al = np.array(one)[..., 3]
    one = Image.fromarray(np.dstack([np.array(one)[..., :3], np.where(al > 110, 255, 0)]).astype(np.uint8), "RGBA")
    out = Image.new("RGBA", (w, h))
    for i in range(k):
        out.paste(one, (i * (w // k), 0))
    if k * (w // k) < w:   # a remainder: the first column again
        out.paste(one.crop((0, 0, w - k * (w // k), h)), (k * (w // k), 0))
    return out


# LR-185: a frieze along the wall under the roof (codex's strip): the set -> its walls, the strip, its rows, its top row in the panel
FRIEZES = {"hellenic": (("a", "b", "c"), "meander", 9, 40), "norse": (("a", "b", "c"), "carved_wood", 8, 40)}


def with_frieze(p, s, k):
    """the wall panel with the belt's frieze laid across it, a little below the roof's eave"""
    f = FRIEZES.get(s)
    band = trim_band(f[1]) if f and k in f[0] else None
    if band is None:
        return p
    strip = trim_strip(band, p.width, f[2])
    out = p.copy()
    out.alpha_composite(Image.new("RGBA", (p.width, 1), (0, 0, 0, 90)), (0, f[3] + f[2]))   # its shadow on the wall under it
    out.alpha_composite(strip, (0, f[3]))
    return out


def trim_curb(s):
    """the border round the floors from codex's kerb: the upper 10 rows its top, the lower 6 its face (darker, the lip's shadow)"""
    band = trim_band(TRIM_CURB[s])
    if band is None:
        return curb_strip(CURBS[s], SETS.index(s) + 185)
    top = np.array(trim_strip(band, 64, 10).convert("RGB")).astype(float)
    if s in TRIM_CURB_TINT:
        top *= _rgb(CURBS[s]) / np.maximum(1, top.reshape(-1, 3).mean(0))
    face = top[4:10] * np.array([0.56, 0.7, 0.7, 0.7, 0.66, 0.5])[:, None, None]
    top[9] *= 1.1   # the lip catches the light
    return Image.fromarray(np.clip(np.vstack([top, face]), 0, 255).astype(np.uint8), "RGB").convert("RGBA")


def _rgb(h):
    return np.array([int(h[i:i + 2], 16) for i in (1, 3, 5)], float)


# LR-185: the porch's columns by the belt: how many faces round the shaft, its radius at the foot and the top
# (times the post's half width), the rings of the base and of the capital from the foot up (r0 at the ring's
# foot, r1 at its top, its height in metres, its faces, its picture: shaft, trim, stone (the curb) or col)
COLUMN_STYLES = {
    "hellenic": {"sides": 12, "r0": 1.0, "r1": 0.84,
                 "base": [{"r0": 1.6, "r1": 1.6, "h": 0.1, "sides": 4, "mat": "stone"}, {"r0": 1.25, "r1": 1.12, "h": 0.06, "mat": "trim"}],
                 "cap": [{"r0": 0.88, "r1": 0.92, "h": 0.05, "mat": "trim", "k": 0.82}, {"r0": 0.95, "r1": 1.45, "h": 0.1, "mat": "trim"},
                         {"r0": 1.62, "r1": 1.62, "h": 0.08, "sides": 4, "mat": "trim"}]},
    "nilotic": {"sides": 8, "r0": 0.82, "r1": 1.0,
                "base": [{"r0": 1.45, "r1": 1.35, "h": 0.08, "sides": 12, "mat": "stone"}],
                "cap": [{"r0": 1.03, "r1": 1.03, "h": 0.1, "mat": "trim"}, {"r0": 1.0, "r1": 1.6, "h": 0.22, "sides": 8, "mat": "trim"},
                        {"r0": 1.6, "r1": 1.2, "h": 0.07, "sides": 8, "mat": "trim", "k": 0.9}, {"r0": 0.95, "r1": 0.95, "h": 0.07, "sides": 4, "mat": "col"}]},
    "mesopotamian": {"sides": 12, "r0": 1.05, "r1": 0.95,
                     "base": [{"r0": 1.6, "r1": 1.6, "h": 0.16, "sides": 4, "mat": "stone"}],
                     "cap": [{"r0": 1.08, "r1": 1.08, "h": 0.07, "mat": "trim"}, {"r0": 1.5, "r1": 1.5, "h": 0.1, "sides": 4, "mat": "col"}]},
    "forest": {"sides": 4, "r0": 1.0, "r1": 1.0,
               "base": [{"r0": 1.7, "r1": 1.45, "h": 0.09, "sides": 6, "mat": "stone"}],
               "cap": [{"r0": 1.0, "r1": 1.38, "h": 0.12, "sides": 4, "mat": "trim"}]},
    "norse": {"sides": 8, "r0": 1.05, "r1": 0.95,
              "base": [{"r0": 1.75, "r1": 1.4, "h": 0.11, "sides": 7, "mat": "stone"}],
              "cap": [{"r0": 0.98, "r1": 0.98, "h": 0.2, "mat": "trim"}, {"r0": 1.4, "r1": 1.62, "h": 0.06, "sides": 4, "mat": "col"}]},
    "steppe": {"sides": 6, "r0": 1.0, "r1": 0.92,
               "base": [{"r0": 1.4, "r1": 1.3, "h": 0.06, "sides": 6, "mat": "stone"}],
               "cap": [{"r0": 0.95, "r1": 0.95, "h": 0.13, "mat": "trim"}, {"r0": 1.32, "r1": 1.32, "h": 0.06, "sides": 4, "mat": "col"}]},
}


def column_pics(s, seed):
    """LR-185: a column's pictures: the shaft unrolled round its girth (48 px for the whole turn, 128 rows from
    the capital down) and the trim of its rings (48 x 16): fluted marble, a bundle of painted papyrus stems,
    the cone mosaic of the mud-brick halls, hewn timber with its grain (carved below the head in the north)"""
    rng = np.random.default_rng(seed)
    W, H = 48, 128
    base = _rgb(COLUMNS[s])
    sh = np.ones((H, W, 3)) * base
    tr = np.ones((16, W, 3)) * base
    grain = rng.normal(1.0, 0.025, (H, W))
    if s == "hellenic":
        prof = [0.74, 0.96, 1.08, 1.02]                      # a flute: its arris, the lit side, the hollow
        for x in range(W):
            sh[:, x] *= prof[x % 4]
        veins = np.cumsum(rng.normal(0, 0.6, (H, 3)), axis=0)
        for v in veins.T:                                    # faint grey veins wander down the marble
            xs = (np.arange(H) * 0 + rng.integers(0, W) + v).astype(int) % W
            sh[np.arange(H), xs] *= 0.93
        sh *= grain[..., None]
        tr *= rng.normal(1.0, 0.02, (16, W))[..., None]
        tr[7] *= 0.8                                         # an incised line round the echinus
    elif s == "nilotic":
        stems = 8
        prof = np.array([0.74, 0.92, 1.06, 1.12, 1.0, 0.8])  # six columns of pixels per stem: round to the eye
        for x in range(W):
            sh[:, x] *= prof[x % 6]
        sh *= grain[..., None]
        bands = [("#2e5c8a", 3), ("#d8b684", 1), ("#a3402c", 3), ("#d8b684", 1), ("#2e5c8a", 3), ("#d8b684", 1), ("#c79a3a", 2)]
        y = 2
        for c, n in bands:                                   # the bindings under the capital
            for _ in range(n):
                sh[y] = _rgb(c) * prof[np.arange(W) % 6][:, None]
                y += 1
        for x in range(W):                                   # the capital: petals of the open papyrus
            k = x % 6
            col = _rgb("#3f7a5c") if k in (1, 2, 3) else _rgb("#2e5c8a") if k == 4 else _rgb("#d8b684")
            tr[:, x] = col * (0.85 + 0.25 * (k in (2, 3)))
        tr[:3] = _rgb("#a3402c")
        tr[13:] = _rgb("#c79a3a")
        del stems
    elif s == "mesopotamian":
        cols = {"r": _rgb("#9c3b28"), "k": _rgb("#2a2420"), "w": _rgb("#e8dcc0")}
        sh = np.ones((H + 3, W, 3)) * base
        for y in range(0, H, 3):                             # clay cones, their painted heads in zigzags
            for x in range(0, W, 3):
                band = ((y // 3) + abs(((x // 3) % 8) - 4)) % 6
                c = cols["r"] if band < 2 else cols["k"] if band < 4 else cols["w"]
                sh[y:y + 3, x:x + 3] = c * 0.86
                sh[y + 1, x + 1] = c * 1.12
                sh[y:y + 3, x + 2] *= 0.8
                sh[y + 2, x:x + 3] *= 0.8
        sh = sh[:H] * grain[..., None]
        tr[:] = _rgb("#2a2420")
        for x in range(1, W, 4):
            tr[6:10, x:x + 2] = cols["w"]
        tr[0] *= 1.3
        tr[15] *= 0.7
    else:                                                    # timber: the grain runs down the post
        streak = np.cumsum(rng.normal(0, 0.35, (W,)))
        for x in range(W):
            sh[:, x] *= 1.0 + 0.06 * np.sin(x * 1.7 + streak[x]) + rng.normal(0, 0.03)
        for _ in range(60):                                  # dark streaks of the grain
            x, y0 = int(rng.integers(0, W)), int(rng.integers(0, H))
            sh[y0:y0 + int(rng.integers(6, 30)), x] *= 0.8
        for _ in range(3):                                   # knots
            x, y = int(rng.integers(2, W - 3)), int(rng.integers(30, H - 4))
            sh[y - 2:y + 3, x - 1:x + 2] *= 0.62
            sh[y, x] *= 0.7
        for _ in range(2):                                   # checks: the drying cracks
            x, y0 = int(rng.integers(0, W)), int(rng.integers(20, H - 40))
            sh[y0:y0 + int(rng.integers(14, 40)), x] *= 0.5
        sh *= grain[..., None]
        tr *= 0.86
        tr *= rng.normal(1.0, 0.04, (16, W))[..., None]
        tr[0] *= 1.25
        if s == "norse":                                     # an interlace carved under the head
            for y in range(4, 20):
                for x in range(W):
                    if (x + y) % 8 in (0, 1) or (x - y) % 8 in (0, 1):
                        sh[y, x] *= 0.62
                    elif (x + y) % 8 == 2 or (x - y) % 8 == 2:
                        sh[y, x] *= 1.12
            for x in range(W):
                if (x // 2) % 2 == 0:
                    tr[4:12, x] *= 0.7
        if s == "steppe":                                    # painted: a red post with a white-and-blue band
            sh[2:14] = sh[2:14] / base * _rgb("#a3402c")
            for x in range(W):
                for y in range(5, 11):
                    if abs((x % 8) - 4) < (y - 4):
                        sh[y, x] = _rgb("#e8dcc0") * 0.95
            tr[:] = tr / base * _rgb("#2e5c8a")
            tr[0], tr[15] = _rgb("#e8dcc0"), _rgb("#e8dcc0") * 0.8
    if s in ("forest",):                                     # the adze's facets near the head of a hewn post
        sh[0:2] *= 0.85
    pic = lambda a: Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB").convert("RGBA")
    return pic(sh), pic(tr)


def mean_hex(t, k=1.0):
    a = np.array(t.convert("RGB")).reshape(-1, 3).mean(axis=0) * k
    return "#%02x%02x%02x" % tuple(int(max(0, min(255, v))) for v in a)


def atlas(items, width=1024):
    """shelf packing with a 1 px gap; -> image, rects"""
    x = y = 1
    rowh = 0
    rects = {}
    for name, t in items:
        if x + t.width + 1 > width:
            x, y, rowh = 1, y + rowh + 1, 0
        rects[name] = {"x": x, "y": y, "w": t.width, "h": t.height}
        x += t.width + 1
        rowh = max(rowh, t.height)
    im = Image.new("RGBA", (width, y + rowh + 1), (0, 0, 0, 0))
    for name, t in items:
        im.paste(t, (rects[name]["x"], rects[name]["y"]))
    return im, rects


def main():
    # the legacy generator's atlas, twice as large
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "content_gen", "gen_build_mats_2d.py")])
    old = json.load(open(os.path.join(SPR, "build_mats.json"), encoding="utf-8"))
    oim = Image.open(os.path.join(SPR, "build_mats.png")).convert("RGBA")
    items = []
    for name, r in old["sprites"].items():
        t = oim.crop((r["x"], r["y"], r["x"] + r["w"], r["y"] + r["h"]))
        items.append((name, t.resize((t.width * 2, t.height * 2), Image.NEAREST)))
    data = {k: v for k, v in old.items() if k != "sprites"}
    data["px_per_m"] = PX
    data["_doc"] += (" LR-182: атлас собирает tools/content_gen/vibe_art/pack.py (32 px на метр): к прежним материалам добавлены наборы поясов сеттинга"
                     " (исходники нарисованы через codex, tools/content_gen/vibe_art/raw2). style_sets: стиль построек культуры (build_style) -> набор;"
                     " sets: набор -> какой материал набора заменяет базовый (log, plank, daub, stone, brick), пол комнат (floor), цвет столбов веранды (column), цвет каменного бортика вокруг полов (curb) и его картинка (curb_pic: 2 м в длину, верхние 10 строк — верх, нижние 6 — лицо);"
                     " у материала набора свои door и window (картинка, размер по ней)."
                     " LR-185: aged и aged_shade у материала — панели состаренной стены (солнечная и теневая сторона, втрое длиннее обычной), aged у покрытия —"
                     " состаренная кровля; их делает weather.py по маскам (рельеф картинки, швы, высота над землёй, потёки от свеса, шум): грязь и мох в швах и у земли,"
                     " потёки, сколы и трещины с освещением по нормалям. Стареют дома из decals.json share. covers.<покрытие>.finial — навершие на концах конька"
                     " двускатной крыши (knob, cross, none); бортик вокруг полов (curb_pic) из полос codex (raw6/trim_kerb_*), фриз под крышей на части стен (FRIEZES в pack.py: меандр у эллинов, резьба на Севере); details: cap_outline_px обводка конька и рёбер, edge_px линии по краям ската, fascia_m высота карнизной"
                     " доски, verge_board во сколько ветровая доска светлее, slope_grade тон ската от свеса к коньку, finial_m высота навершия, back_shade тон ската, уходящего от зрителя."
                     " columns: колонны веранды по набору: sides граней ствола, r0/r1 радиус ствола у подножия и вверху (в полуширинах столба),"
                     " base и cap — кольца базы и капители снизу вверх (r0, r1, h в метрах, sides, mat: shaft, trim, stone — бортик, col — цвет column; k — тон),"
                     " pic — ствол развёрнутый по окружности (48 px на оборот, строки от капители вниз), trim — картинка колец, tops — цвет верхних граней колец."
                     " Карты нормалей: tools/content_gen/gen_normals_2d.py делает <атлас>_n.png из самих картинок (запускать после pack.py); normal_light — сила света"
                     " по нормалям на стенах и кровле (окно при загрузке собирает по копии атласа на каждую сторону света; 0 выключает).")
    data["style_sets"] = STYLE_SETS
    data["sets"] = {}
    for s in SETS:
        for r in ("roof_a", "roof_b"):
            t = load("out2", s, r + ".png")
            items.append((f"{s}_{r}", twice_down(t)))
            data["covers"][f"{s}_{r}"] = {"ridge": mean_hex(t, 1.22), "valley": mean_hex(t, 0.5), "fascia": mean_hex(t, 0.62), "finial": FINIALS[s]}
        for o in ("door", "window", "floor"):
            items.append((f"{s}_{o}", load("out2", s, o + ".png")))
        items.append((f"{s}_curb", trim_curb(s)))   # LR-185: codex's kerb
        ent = {"floor": f"{s}_floor", "column": COLUMNS[s], "curb": CURBS[s], "curb_pic": f"{s}_curb"}
        csh, ctr = column_pics(s, SETS.index(s) + 1850)
        items += [(f"{s}_column", csh), (f"{s}_column_trim", ctr)]
        data.setdefault("columns", {})[s] = dict(COLUMN_STYLES[s], pic=f"{s}_column", trim=f"{s}_column_trim",
                                                 tops={"shaft": mean_hex(csh.crop((0, 0, 48, 8)), 1.1), "trim": mean_hex(ctr, 1.1),
                                                       "stone": CURBS[s], "col": COLUMNS[s]})
        for k in ("a", "b", "c"):
            mode, roof = WALLS[s][k]
            t = load("out2", s, f"wall_{k}.png")
            items.append((f"{s}_wall_{k}", with_frieze(panel(t, mode), s, k)))   # LR-185: a frieze (codex) on some
            data["materials"][f"{s}_{k}"] = {"faces": [f"{s}_wall_{k}"], "top": mean_hex(t, 0.7), "roof": f"{s}_{roof}",
                                              "door": f"{s}_door", "window": f"{s}_window",
                                              "chimney": "" if s in ("hellenic", "nilotic", "mesopotamian", "steppe") else "chimney_stone"}
        for base, k in WALLS[s]["of"].items():
            ent[base] = f"{s}_{k}"
        data["sets"][s] = ent
    # LR-185: what time leaves, by masks (weather.py): every wall's panel three panels long, for the sunny
    # and for the shaded sides, every covering two tiles by two
    byname = dict(items)
    for m, e in data["materials"].items():
        for key, sh in (("aged", False), ("aged_shade", True)):
            n = f"{m}_{key}"
            items.append((n, weather.wall(byname[e["faces"][0]], n, 3, sh)))
            e[key] = [n]
    for c, e in data["covers"].items():
        t = byname[c]
        n = f"{c}_aged"
        items.append((n, twice_down(weather.roof(t.crop((0, 0, t.width, t.height // 2)), n, 2))))
        e["aged"] = [n]
    im, rects = atlas(items)
    data["sprites"] = rects
    im.save(os.path.join(SPR, "build_mats.png"), optimize=True)
    with open(os.path.join(SPR, "build_mats.json"), "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("build_mats", im.size, len(rects))

    # furniture
    items, things, views = [], {}, {}
    gen = json.load(open(os.path.join(HERE, "out", "index.json"), encoding="utf-8"))["furniture"]
    for name in gen:
        items.append((f"generic_{name}", load("out", name + ".png")))
    for name in OUT3:   # LR-203: village things cut from codex's raw3/village_decor.png by floors.py
        items.append((f"generic_{name}", load("out3", name + ".png")))
    for s in SETS:
        for k in range(12):
            p = os.path.join(HERE, "out2", s, f"f{k:02d}.png")
            if os.path.exists(p):
                items.append((f"{s}_{k:02d}", Image.open(p).convert("RGBA")))
                for view in ("back", "side"):   # LR-185
                    pv = os.path.join(HERE, "out2", s, f"f{k:02d}_{view}.png")
                    if os.path.exists(pv):
                        items.append((f"{s}_{k:02d}_{view}", Image.open(pv).convert("RGBA")))
                        views.setdefault(f"{s}_{k:02d}", {})[view] = f"{s}_{k:02d}_{view}"
    names = {n for n, _ in items}
    for typ, m in FURN.items():
        e = {}
        for key, v in m.items():
            n = f"generic_{v}" if key == G else f"{key}_{v:02d}"
            if n in names:
                e["default" if key == G else key] = n
        things[typ] = e
    im, rects = atlas(items)
    im.save(os.path.join(SPR, "furniture2d.png"))
    doc = ("LR-182: мебель и утварь 2D-клиента пиксель-артом (32 px на метр; исходники нарисованы через codex, tools/content_gen/vibe_art, сборка pack.py)."
           " things: тип объекта -> картинка по набору пояса (ключи как sets в build_mats.json; default — если у набора своей нет)."
           " Картинка ставится стоймя на клетку объекта: низ на foot_m метра южнее центра клетки. Объекты без записи рисуются прежними значками."
           " style_sets и наборы берутся из build_mats.json. Правка подхватывается при запуске окна.")
    with open(os.path.join(SPR, "furniture2d.json"), "w", encoding="utf-8") as f:
        json.dump({"_doc": doc, "image": "furniture2d.png", "normal_light": 0.9, "px_per_m": PX, "foot_m": 0.4, "things": things, "views": views, "sprites": rects}, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("furniture2d", im.size, len(rects))


if __name__ == "__main__":
    main()
