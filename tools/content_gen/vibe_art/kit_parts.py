#!/usr/bin/env python3
"""LR-185: stand-in parts of the trees, drawn by code at the game's scale (32 px a metre), so the
window's assembler can be tried on every kind before codex draws the real parts (raw4/parts_<kind>.png
wins over these when it is there). A kit: trunks, boughs (or fronds), clumps of foliage (or tiers of
needles), and the form the window assembles them by (round, tier, column, palm, bush, bare).
Used by pack_nature.py; run alone to see a contact sheet:  python3 kit_parts.py out.png"""
import math
import random
import sys

import numpy as np
from PIL import Image

LIGHT = np.array([-0.55, -0.6, 0.58])   # towards the sun: left, up (the picture's y down), out
LIGHT = LIGHT / np.linalg.norm(LIGHT)


def hexs(*cs):
    return [np.array([int(c[i:i + 2], 16) for i in (1, 3, 5)], float) for c in cs]


def ramp(pal, t):
    """a tone 0..1 on a palette of a few colours, by steps (pixel art keeps its flats)"""
    k = min(len(pal) - 1, max(0, int(t * len(pal))))
    return pal[k]


def to_img(rgb, alpha, keep_rows=False):
    a = np.zeros(alpha.shape + (4,), np.uint8)
    a[..., :3] = np.clip(rgb, 0, 255).astype(np.uint8)
    a[..., 3] = np.where(alpha, 255, 0)
    im = Image.fromarray(a, "RGBA")
    bb = im.getbbox()
    if bb and keep_rows:   # cut the sides only: the rows keep where the base is
        bb = (bb[0], 0, bb[2], im.height)
    return im.crop(bb) if bb else im


def outline(rgb, alpha, dark, k=0.45):
    """the edge pixels darkened: the hard contour of the pixel art"""
    m = alpha.copy()
    edge = m & ~(np.roll(m, 1, 0) & np.roll(m, -1, 0) & np.roll(m, 1, 1) & np.roll(m, -1, 1))
    rgb[edge] = rgb[edge] * k + dark * (1 - k) * 0.5
    return rgb


# ---------------------------------------------------------------------------- foliage
def blob(rnd, w, h, pal, n=None, holes=0.0, speck=None, flat=1.0, rough=1.0):
    """a clump of leaves: many round masses (their own light each), a dark outline, leaf notches and glints"""
    W, H = w + 6, h + 6
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    alpha = np.zeros((H, W), bool)
    lit = np.full((H, W), -9.0)
    n = n or max(5, int(w * h / 260))
    cx, cy = W / 2, H / 2
    for i in range(n):
        # masses inside the ellipse, the bigger ones in the middle, the top ones drawn last (in front)
        a = rnd.uniform(0, 2 * math.pi)
        d = math.sqrt(rnd.random()) * 0.78
        r = rnd.uniform(0.18, 0.3) * min(w, h) * (1.15 - 0.4 * d) * rough
        x = cx + math.cos(a) * d * (w / 2 - r * 0.6)
        y = cy + math.sin(a) * d * (h / 2 - r * 0.6) * flat
        dx, dy = (xx - x) / r, (yy - y) / r
        dd = dx * dx + dy * dy
        inside = dd <= 1.0
        nz = np.sqrt(np.clip(1 - dd, 0, 1))
        sh = dx * LIGHT[0] + dy * LIGHT[1] + nz * LIGHT[2]
        sh = sh + 0.12 * (1 - y / H) - 0.25 * (y / H) * 0.6     # the crown's top in the sun, its foot in its own shade
        take = inside & (sh > lit - 0.35 * (y / H))
        lit[take] = sh[take]
        alpha |= inside
    cut = np.zeros((H, W), bool)
    if holes > 0:   # light through the crown (cut after the outline: no dark rings round the gaps)
        for _ in range(int(holes * w * h / 90)):
            x, y = rnd.uniform(4, W - 4), rnd.uniform(4, H - 4)
            r = rnd.uniform(1.0, 2.0)
            cut |= ((xx - x) ** 2 + (yy - y) ** 2) <= r * r
    t = np.clip((lit + 0.35) / 1.25, 0, 0.999)
    rgb = np.zeros((H, W, 3))
    for k in range(len(pal)):
        m = (t * len(pal)).astype(int) == k
        rgb[m] = pal[k]
    # leaves: notches of the next darker tone and glints of the next lighter one
    noise = np.array([[rnd.random() for _ in range(W)] for _ in range(H)])
    idx = np.clip((t * len(pal)).astype(int), 0, len(pal) - 1)
    for k in range(1, len(pal)):
        m = (idx == k) & (noise < 0.16)
        rgb[m] = pal[k - 1]
    for k in range(len(pal) - 1):
        m = (idx == k) & (noise > 0.9) & (np.roll(idx, 1, 0) >= k)
        rgb[m] = pal[k + 1]
    if speck:   # blossoms, fruit
        col, share = speck
        for _ in range(int(share * w * h / 40)):
            x, y = int(rnd.uniform(3, W - 4)), int(rnd.uniform(3, H - 4))
            if alpha[y, x] and alpha[y + 1, x + 1]:
                rgb[y, x] = col
                rgb[y + 1, x] = col * 0.7
                if rnd.random() < 0.5:
                    rgb[y, x + 1] = col * 0.85
    rgb = outline(rgb, alpha, pal[0] * 0.6)
    return to_img(rgb, alpha & ~cut)


def tier(rnd, w, h, pal):
    """a tier of a spruce: a skirt of drooping boughs, its lower edge ragged, needles stroked outward and down"""
    W, H = w + 4, h + 4
    alpha = np.zeros((H, W), bool)
    rgb = np.zeros((H, W, 3))
    c = W / 2
    top = 1
    for x in range(W):
        u = abs(x - c) / (w / 2)
        if u > 1:
            continue
        y0 = top + u * h * 0.62
        y1 = h * (0.86 + 0.12 * u) + rnd.uniform(-1.5, 1.5) * (0.5 + u)
        if x % 5 in (0, 1):   # bough tips hang lower
            y1 += 2.5 * u
        for y in range(int(y0), min(H, int(y1) + 1)):
            alpha[y, x] = True
            fy = (y - y0) / max(1, y1 - y0)
            side = -1 if x < c else 1
            sh = 0.62 - 0.45 * fy - 0.25 * side * u + 0.18 * (1 - u)
            # needle strokes: diagonal bands running out and down from the middle
            band = ((x - c) * 0.6 * side + y * 0.9) % 4
            sh += 0.16 if band < 1 else -0.08 if band > 3 else 0
            rgb[y, x] = ramp(pal, np.clip(sh, 0, 0.999))
    rgb = outline(rgb, alpha, pal[0] * 0.6)
    return to_img(rgb, alpha)


def flame(rnd, w, h, pal):
    """a cypress's column of foliage: a flame-shaped mass, vertical tufts, its sunny side to the left"""
    W, H = w + 4, h + 4
    alpha = np.zeros((H, W), bool)
    rgb = np.zeros((H, W, 3))
    c = W / 2 + rnd.uniform(-1, 1)
    for y in range(H):
        v = y / h
        half = (w / 2) * (math.sin(min(1, v * 1.15) * math.pi * 0.62) ** 0.8) * (1 - 0.15 * v)
        half += rnd.uniform(-1.2, 1.2)
        for x in range(W):
            d = (x - c) / max(1, half)
            if abs(d) > 1 or y > h:
                continue
            alpha[y, x] = True
            sh = 0.55 - 0.42 * d - 0.25 * v + 0.1 * math.sin(y * 0.9 + x * 0.4)
            if (y + int(x * 0.7)) % 6 < 1:
                sh -= 0.18
            rgb[y, x] = ramp(pal, np.clip(sh, 0, 0.999))
    rgb = outline(rgb, alpha, pal[0] * 0.6)
    return to_img(rgb, alpha)


# ---------------------------------------------------------------------------- wood
def trunk(rnd, w, h, bark, kind="plain", lean=0.0, fork=False, flare=0.35):
    """a trunk from its foot up: tapering, a flared root, bark by kind (plain grooves, birch's white with
    black dashes, ringed palm, gnarled olive with hollows), round to the eye (lit on the left)"""
    W, H = w * 2 + 8, h + 2
    alpha = np.zeros((H, W), bool)
    rgb = np.zeros((H, W, 3))
    stems = [(lean, 1.0)] if not fork else [(lean - 0.25, 0.7), (lean + 0.3, 0.62)]
    for si, (ln, wk) in enumerate(stems):
        start = 0 if si == 0 or not fork else int(h * 0.35)
        for y in range(H):
            v = 1 - y / h   # 0 at the foot, 1 at the top
            if v < 0 or (fork and si == 0 and v > 0.95):
                continue
            if fork and v < 0.4 and si == 1:
                continue
            half = w / 2 * (1 - 0.45 * v) * wk + flare * w * max(0, 0.18 - v) / 0.18
            if fork and v < 0.4:
                half = w / 2 * (1 - 0.45 * v) + flare * w * max(0, 0.18 - v) / 0.18
            cx = W / 2 + ln * h * v * v + (kind == "olive") * math.sin(v * 5 + si) * w * 0.18
            for x in range(int(cx - half - 1), int(cx + half + 2)):
                if not (0 <= x < W):
                    continue
                d = (x - cx) / max(0.5, half)
                if abs(d) > 1:
                    continue
                alpha[y, x] = True
                sh = 0.62 - 0.5 * d + 0.05 * v
                if kind == "plain":
                    if (x * 3 + int(y * 0.15) + si) % 5 == 0 or rnd.random() < 0.05:
                        sh -= 0.28
                elif kind == "birch":
                    if rnd.random() < 0.018 or ((y // 3) % 7 == 0 and abs(d) < 0.8 and (x + y // 9) % 4 < 2):
                        sh = 0.02
                elif kind == "palm":
                    if y % 6 < 2:
                        sh -= 0.3 if y % 6 == 0 else -0.12
                elif kind == "olive":
                    if (x * 2 + int(y * 0.3 + math.sin(y * 0.2) * 3)) % 6 < 2:
                        sh -= 0.3
                elif kind == "dead":
                    if (x * 2 + int(y * 0.08)) % 4 == 0:
                        sh -= 0.3
                rgb[y, x] = ramp(bark, np.clip(sh, 0, 0.999))
    if kind == "olive":   # hollows
        for _ in range(2):
            x, y = int(W / 2 + rnd.uniform(-w * 0.2, w * 0.2)), int(rnd.uniform(h * 0.3, h * 0.7))
            for dy in range(-3, 4):
                for dx in range(-2, 3):
                    if dx * dx / 4 + dy * dy / 9 <= 1 and alpha[y + dy, x + dx]:
                        rgb[y + dy, x + dx] = bark[0] * 0.5
    rgb = outline(rgb, alpha, bark[0] * 0.5, 0.35)
    return to_img(rgb, alpha)


def bough(rnd, w, h, bark, twigs=4, thick=3.0, droop=0.0):
    """a bough from its thick end (left) to its tip, curving up (or down), with twigs"""
    W, H = w + 6, h + 6
    alpha = np.zeros((H, W), bool)
    rgb = np.zeros((H, W, 3))

    def stroke(x0, y0, ang, ln, t0, curve):
        x, y = x0, y0
        for i in range(int(ln)):
            f = i / max(1, ln)
            r = t0 * (1 - 0.75 * f)
            ang += curve / ln
            x += math.cos(ang)
            y -= math.sin(ang)
            for dy in range(-int(r) - 1, int(r) + 2):
                for dx in range(-int(r) - 1, int(r) + 2):
                    if dx * dx + dy * dy <= r * r + 0.3:
                        px, py = int(x + dx), int(y + dy)
                        if 0 <= px < W and 0 <= py < H:
                            alpha[py, px] = True
                            rgb[py, px] = ramp(bark, np.clip(0.6 - 0.45 * dy / max(1, r) - 0.15 * f, 0, 0.999))
            yield x, y, ang, f
    pts = list(stroke(2, H * (0.75 if droop <= 0 else 0.25), math.atan2(h * (1 - 2 * max(0, droop)), w) * 0.6, w * 1.05, thick, 0.5 - droop * 1.6))
    for k in range(twigs):
        x, y, ang, f = pts[int(len(pts) * rnd.uniform(0.3, 0.9))]
        side = 1 if k % 2 == 0 else -1
        list(stroke(x, y, ang + side * rnd.uniform(0.5, 0.9), w * rnd.uniform(0.15, 0.3) * (1 - f * 0.5), max(0.6, thick * 0.4 * (1 - f)), side * 0.3))
    rgb = outline(rgb, alpha, bark[0] * 0.5, 0.4)
    return to_img(rgb, alpha)


def frond(rnd, w, h, pal, pose):
    """a palm's frond from its base (left): a midrib arching up, out or down, leaflets hanging from it"""
    W, H = w + 8, 2 * h + 8   # the base in the middle row, so the window hangs every frond from the same point
    alpha = np.zeros((H, W), bool)
    rgb = np.zeros((H, W, 3))
    # the midrib as a parabola: rise at first, then fall by the pose
    rise = {"up": 0.9, "out": 0.45, "down": 0.1, "short": 0.6}[pose]
    fall = {"up": 0.55, "out": 0.75, "down": 1.0, "short": 0.6}[pose]
    base = (3, H / 2)
    pts = []
    for i in range(w):
        f = i / w
        y = base[1] - h * (rise * 2 * f - fall * f * f) * 0.9
        pts.append((base[0] + i, y))
    for i, (x, y) in enumerate(pts):
        f = i / len(pts)
        xi, yi = int(x), int(y)
        if 0 <= yi < H:
            alpha[yi, xi] = True
            rgb[yi, xi] = pal[1]
        if f > 0.06:   # leaflets: down and outward, shorter to the tip, two pixels thick
            ln = (1 - f) * h * 0.5 + 4
            for side in (-1, 1):
                for j in range(int(ln)):
                    lx = int(x + j * 0.35)
                    ly = int(y + j * (0.85 if side > 0 else 0.2) - (j * 0.35 if side < 0 else 0))
                    for ox in (0, 1):
                        if 0 <= lx + ox < W and 0 <= ly < H:
                            alpha[ly, lx + ox] = True
                            sh = 0.85 - 0.45 * j / ln - (0.3 if side > 0 else 0) - 0.12 * f - (0.2 if (i // 2) % 3 == 0 else 0)
                            rgb[ly, lx + ox] = ramp(pal, np.clip(sh, 0, 0.999))
    rgb = outline(rgb, alpha, pal[0] * 0.6, 0.6)
    return to_img(rgb, alpha, keep_rows=True)


# ---------------------------------------------------------------------------- the kits
LEAF = {
    "birch": hexs("#2f4a1c", "#4d7426", "#77a136", "#a8c851", "#d2e07a"),
    "olive": hexs("#2c3622", "#465636", "#66784c", "#8a9a68", "#b0bb8c"),
    "linden": hexs("#1f3a18", "#335a22", "#4f7d2c", "#77a23a", "#a6c65a"),
    "spruce": hexs("#0f2218", "#1a3524", "#284d32", "#3a6a42", "#5a8a58"),
    "pine": hexs("#16281a", "#24402a", "#355c38", "#4f7c46", "#77a05c"),
    "cypress": hexs("#0f1f14", "#1b3320", "#2a4a2c", "#3f673a", "#5e8650"),
    "palm": hexs("#22381a", "#3a5a24", "#56802e", "#7ea83c", "#b0cc5a"),
    "bush": hexs("#1d3517", "#30531f", "#4a7428", "#6f9a36", "#9dbe52"),
}
BARK = {
    "birch": hexs("#3a3430", "#bcb6a8", "#ddd8cc", "#f2efe6", "#ffffff"),
    "olive": hexs("#3b3226", "#5f5242", "#80705c", "#a29078", "#bfae94"),
    "linden": hexs("#2e2218", "#4a3726", "#664c34", "#7f6244", "#9a7a56"),
    "spruce": hexs("#24170f", "#3a2617", "#553821", "#6e4a2c", "#8a5f3a"),
    "pine": hexs("#3a1e12", "#5e3220", "#86492c", "#a8623a", "#c4804e"),
    "cypress": hexs("#2a1c12", "#45301e", "#5e432c", "#7a5a3c", "#957252"),
    "palm": hexs("#3a2c1c", "#5a462c", "#7a603e", "#98805a", "#b8a07a"),
    "dead": hexs("#3a3632", "#5a5550", "#7c766e", "#9c968c", "#bcb6aa"),
}


def top_dx(im):
    """where a trunk's top row is, from the picture's middle (art px; + to the right)"""
    a = np.array(im)[..., 3] > 0
    for y in range(a.shape[0]):
        xs = np.nonzero(a[y])[0]
        if len(xs):
            return float(xs.mean() - a.shape[1] / 2)
    return 0.0


def kit(kind, seed):
    """-> (form, {trunks: [img], boughs: [(img, thick_right)], clumps: [img]}, size, sway)"""
    rnd = random.Random(seed)
    L, B = LEAF.get(kind), BARK.get(kind)
    T, Bo, C = [], [], []
    form, size, sway = "round", [0.85, 1.15], 0.06
    if kind == "birch":
        T = [trunk(rnd, 13, 150 + k * 10, B, "birch", lean=rnd.uniform(-0.06, 0.06), flare=0.15) for k in range(3)]
        Bo = [(bough(rnd, 44, 26, BARK["dead"], 3, 2.0, droop=0.15), False) for _ in range(3)]
        C = [blob(rnd, 86, 100, L, holes=0.35, flat=1.0)] + [blob(rnd, 46 + 8 * k, 44 + 6 * k, L, holes=0.35) for k in range(3)]
    elif kind == "olive":
        T = [trunk(rnd, 34, 62 + 8 * k, B, "olive", lean=rnd.uniform(-0.12, 0.12), fork=k == 1, flare=0.4) for k in range(3)]
        Bo = [(bough(rnd, 52, 30, B, 3, 3.0), False) for _ in range(3)]
        C = [blob(rnd, 120, 66, L, holes=0.45, flat=0.8)] + [blob(rnd, 56 + 10 * k, 38 + 5 * k, L, holes=0.4) for k in range(3)]
        size = [0.75, 1.1]
    elif kind in ("linden", "fruit"):
        Lk = LEAF["linden"]
        T = [trunk(rnd, 28, 78 + 8 * k, BARK["linden"], "plain", lean=rnd.uniform(-0.05, 0.05)) for k in range(3)]
        Bo = [(bough(rnd, 70, 40, BARK["linden"], 4, 3.5), False) for _ in range(3)]
        speck = (hexs("#c8352c")[0], 0.7) if kind == "fruit" else (hexs("#e8e08a")[0], 0.25)
        C = [blob(rnd, 126, 112, Lk, speck=speck)] + [blob(rnd, 64 + 12 * k, 52 + 9 * k, Lk, speck=speck) for k in range(3)]
        if kind == "fruit":
            T = [trunk(rnd, 22, 52 + 6 * k, BARK["linden"], "plain", lean=rnd.uniform(-0.1, 0.1)) for k in range(3)]
            C = [blob(rnd, 96, 80, Lk, speck=speck)] + [blob(rnd, 50 + 10 * k, 40 + 8 * k, Lk, speck=speck) for k in range(3)]
            size = [0.8, 1.1]
    elif kind == "spruce":
        form = "tier"
        T = [trunk(rnd, 12, 230 + 12 * k, B, "plain", flare=0.3) for k in range(2)]
        C = [tier(rnd, wd, int(wd * 0.62), L) for wd in (136, 124, 112, 100, 88, 76, 64, 52, 40, 28)] + [flame(rnd, 14, 30, L)]
        sway = 0.03
    elif kind == "pine":
        T = [trunk(rnd, 18, 170 + 14 * k, B, "plain", lean=rnd.uniform(-0.08, 0.08), flare=0.2) for k in range(3)]
        Bo = [(bough(rnd, 46, 22, B, 2, 2.2), False) for _ in range(3)]
        C = [blob(rnd, 130, 62, L, flat=0.7, rough=1.2)] + [blob(rnd, 64 + 12 * k, 36 + 5 * k, L, flat=0.7) for k in range(3)]
        form = "crown_high"
    elif kind == "cypress":
        form = "column"
        T = [trunk(rnd, 12, 40, B, "plain", flare=0.2)]
        C = [flame(rnd, 52, 170, L)] + [flame(rnd, 40 - 6 * k, 90 - 15 * k, L) for k in range(3)]
        sway = 0.03
    elif kind == "palm":
        form = "palm"
        T = [trunk(rnd, 17, 220 + 16 * k, B, "palm", lean=rnd.uniform(-0.1, 0.1), flare=0.15) for k in range(3)]
        Bo = [(frond(rnd, 92, 46, L, p), False) for p in ("up", "out", "down", "short", "out", "down")]
        C = [blob(rnd, 22, 16, hexs("#3a2a14", "#6a4a1c", "#9a6a24", "#c48a30", "#e0b050"))]   # the heart with dates
        sway = 0.05
    elif kind == "bush":
        form = "bush"
        C = [blob(rnd, 72, 50, L, flat=0.8)] + [blob(rnd, 40 + 8 * k, 30 + 6 * k, L) for k in range(3)]
        size = [0.7, 1.2]
        sway = 0.04
    elif kind == "acacia_dead":
        form = "bare"
        D = BARK["dead"]
        T = [trunk(rnd, 30, 100 + 10 * k, D, "dead", lean=rnd.uniform(-0.15, 0.15), fork=True, flare=0.2) for k in range(3)]
        Bo = [(bough(rnd, 62 + 8 * k, 44, D, 5, 4.5, droop=0.1 * (k % 2)), False) for k in range(4)]
        sway = 0.0
    return form, {"trunks": T, "boughs": Bo, "clumps": C}, size, sway


KINDS = ["birch", "olive", "linden", "fruit", "spruce", "pine", "cypress", "palm", "bush", "acacia_dead"]

if __name__ == "__main__":
    tiles = []
    for i, k in enumerate(KINDS):
        form, parts, _, _ = kit(k, 4000 + i)
        tiles += parts["trunks"] + [b for b, _ in parts["boughs"]] + parts["clumps"]
    W = sum(t.width + 4 for t in tiles[:40])
    rows, x, y, rowh = [], 0, 0, 0
    sheet = Image.new("RGBA", (1600, 1400), (255, 0, 255, 255))
    for t in tiles:
        if x + t.width > 1600:
            x, y, rowh = 0, y + rowh + 4, 0
        sheet.paste(t, (x, y), t)
        x += t.width + 4
        rowh = max(rowh, t.height)
    sheet.crop((0, 0, 1600, y + rowh)).save(sys.argv[1] if len(sys.argv) > 1 else "kit_parts.png")
