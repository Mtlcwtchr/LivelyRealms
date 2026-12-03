# LR-180: pixel materials of the procedural buildings of the 2D client's 3D view: wall faces
# (2 m x 3 m panels, 16 px a metre, they tile along the wall), doors, windows and roof
# coverings. The window draws walls and roofs as geometry from the building's plan and lays
# these on it (tools/game_2d/native/window2d.cpp, drawWallBox / drawRoofSolid).
# Writes content/sprites_2d/build_mats.png and build_mats.json. Needs Pillow.
import json
import os
import random

from PIL import Image

ROOT = os.path.normpath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT = os.path.join(ROOT, "content", "sprites_2d")
W, H = 32, 48   # a wall panel: 2 m wide, 3 m tall


def hx(c):
    return (int(c[1:3], 16), int(c[3:5], 16), int(c[5:7], 16), 255)


class Tex:
    def __init__(self, w, h, base):
        self.w, self.h = w, h
        self.p = [[hx(base)] * w for _ in range(h)]

    def put(self, x, y, c, wrap=True):
        if wrap:
            x %= self.w
        if 0 <= x < self.w and 0 <= y < self.h:
            self.p[y][x] = hx(c) if isinstance(c, str) else c

    def rect(self, x0, y0, x1, y1, c):
        for y in range(y0, y1):
            for x in range(x0, x1):
                self.put(x, y, c)

    def img(self):
        im = Image.new("RGBA", (self.w, self.h))
        im.putdata([c for row in self.p for c in row])
        return im


def plinth(t, r, tones, top):
    """a stone footing along the bottom: `top` px of blocks"""
    y0 = t.h - top
    t.rect(0, y0, t.w, t.h, tones[1])
    x = 0
    while x < t.w:
        w = r.choice([5, 6, 7, 8])
        c = r.choice(tones[1:3])
        t.rect(x, y0 + 1, min(t.w, x + w - 1), t.h - 1, c)
        for k in range(x, min(t.w, x + w - 1)):
            t.put(k, y0 + 1, tones[3])
        x += w
    for x in range(t.w):
        t.put(x, y0, tones[0])
        t.put(x, t.h - 1, tones[0])


STONE = ["#2e2a28", "#4e4944", "#6a645c", "#8a8478", "#a8a294"]


def eave_shadow(t, n=3):
    for y in range(n):
        for x in range(t.w):
            r_, g, b, a = t.p[y][x]
            k = 0.55 + 0.15 * y
            t.p[y][x] = (int(r_ * k), int(g * k), int(b * k), a)


def log_wall(seed):
    r = random.Random(seed)
    tones = ["#2a1a10", "#4a2e1a", "#6a4426", "#865a32", "#a47444", "#bc8e58"]
    t = Tex(W, H, tones[2])
    n = 6
    lh = (H - 6) // n   # 7 px a log
    for i in range(n):
        y0 = i * lh
        t.rect(0, y0, W, y0 + 1, tones[5] if i % 2 == 0 else tones[4])   # the lit top
        t.rect(0, y0 + 1, W, y0 + 2, tones[4])
        t.rect(0, y0 + 2, W, y0 + lh - 2, tones[3])
        t.rect(0, y0 + lh - 2, W, y0 + lh - 1, tones[2])
        t.rect(0, y0 + lh - 1, W, y0 + lh, tones[0])                       # the gap
        for _ in range(7):   # grain
            x, y, ln = r.randrange(W), y0 + r.randint(2, lh - 3), r.randint(2, 6)
            for k in range(ln):
                t.put(x + k, y, tones[2])
        if r.random() < 0.6:   # a knot
            x, y = r.randrange(W), y0 + r.randint(2, lh - 4)
            t.put(x, y, tones[1]); t.put(x + 1, y, tones[1]); t.put(x, y + 1, tones[1]); t.put(x + 1, y + 1, tones[2])
        if r.random() < 0.5:   # a crack
            x, y = r.randrange(W), y0 + 3
            for k in range(r.randint(3, 5)):
                t.put(x + k, y, tones[1])
    plinth(t, r, STONE, 6)
    eave_shadow(t)
    return t


def plank_wall(seed):
    r = random.Random(seed)
    tones = ["#2c1c12", "#553722", "#74502e", "#90683c", "#aa804e", "#c09a62"]
    t = Tex(W, H, tones[3])
    x = 0
    while x < W:
        w = r.choice([4, 5, 5, 6])
        c = r.choice([tones[2], tones[3], tones[3], tones[4]])
        t.rect(x, 0, min(W, x + w), H, c)
        for y in range(H):
            t.put(x, y, tones[0] if x else tones[1])
            if w > 4 and r.random() < 0.25:
                t.put(x + r.randint(1, w - 1), y, tones[2] if c != tones[2] else tones[1])
        for y in range(0, H, 1):
            if r.random() < 0.06:
                t.put(x + 1, y, tones[5])
        x += w
    for ry in (3, H - 12):   # the rails with nails
        t.rect(0, ry, W, ry + 3, tones[2])
        t.rect(0, ry, W, ry + 1, tones[4])
        t.rect(0, ry + 3, W, ry + 4, tones[0])
        for nx in range(2, W, 5):
            t.put(nx, ry + 1, tones[0])
    plinth(t, r, STONE, 6)
    eave_shadow(t)
    return t


def daub_wall(seed):
    r = random.Random(seed)
    pl = ["#8c7c62", "#b8a888", "#d6c8a8", "#e8dcc0", "#f4ecd6"]
    tm = ["#22140c", "#3c2616", "#573a22", "#70502e"]
    t = Tex(W, H, pl[2])
    for _ in range(90):   # plaster: soft blotches
        x, y = r.randrange(W), r.randrange(H)
        c = r.choice([pl[1], pl[3], pl[3], pl[2]])
        for k in range(r.randint(1, 3)):
            t.put(x + k, y, c)
    for _ in range(5):   # cracks and stains
        x, y = r.randrange(W), r.randrange(8, H - 12)
        for k in range(r.randint(2, 5)):
            t.put(x + (k // 2), y + k, pl[0])

    def beam_h(y, th=3):
        t.rect(0, y, W, y + th, tm[2])
        t.rect(0, y, W, y + 1, tm[3])
        t.rect(0, y + th, W, y + th + 1, tm[0])
        for x in range(0, W, 7):
            t.put(x + r.randint(0, 3), y + 1, tm[1])

    def beam_v(x, y0, y1, th=3):
        t.rect(x, y0, x + th, y1, tm[2])
        for y in range(y0, y1):
            t.put(x, y, tm[3]); t.put(x + th, y, tm[0])
            if r.random() < 0.15:
                t.put(x + 1, y, tm[1])

    beam_v(0, 0, H - 6)
    beam_v(16, 0, H - 6)
    for k in range(13):   # a brace across the first bay, one in the second's lower half
        for d in range(3):
            t.put(3 + k, 6 + k + d + 2, tm[2] if d else tm[3], wrap=False)
    for k in range(12):
        for d in range(3):
            t.put(31 - k, 24 + k + d, tm[2] if d else tm[3], wrap=False)
    beam_h(3)
    beam_h(22)
    beam_h(H - 10)
    plinth(t, r, STONE, 6)
    eave_shadow(t)
    return t


def stone_wall(seed, tones=None, mortar=None):
    r = random.Random(seed)
    tones = tones or ["#34302c", "#57524a", "#726c62", "#8c867a", "#a6a092", "#bcb6a6"]
    mortar = mortar or tones[0]
    t = Tex(W, H, mortar)
    y = 0
    row = 0
    while y < H:
        rh = r.choice([6, 7, 8]) if y < H - 8 else H - y
        x = -r.randint(0, 6)
        while x < W:
            w = r.choice([6, 7, 8, 9, 11])
            c = r.choice([2, 2, 3, 3, 3, 4])
            x0, x1, y0, y1 = x + 1, x + w, y + 1, y + rh
            for yy in range(y0, y1):
                for xx in range(x0, x1):
                    t.put(xx, yy, tones[c])
            for xx in range(x0, x1):   # lit top, shaded foot
                t.put(xx, y0, tones[min(5, c + 1)])
                t.put(xx, y1 - 1, tones[c - 1])
            for yy in range(y0, y1):
                t.put(x0, yy, tones[min(5, c + 1)])
                t.put(x1 - 1, yy, tones[c - 1])
            for _ in range(2):
                t.put(r.randint(x0 + 1, max(x0 + 1, x1 - 2)), r.randint(y0 + 1, max(y0 + 1, y1 - 2)), tones[c - 1])
            # round the corners into the mortar
            t.put(x0, y0, mortar); t.put(x1 - 1, y1 - 1, mortar)
            x += w
        y += rh
        row += 1
    for _ in range(4):   # moss
        x, yy = r.randrange(W), r.randrange(H - 14, H)
        for k in range(r.randint(1, 3)):
            t.put(x + k, yy, "#56703c")
    eave_shadow(t)
    return t


def brick_wall(seed):
    r = random.Random(seed)
    tones = ["#3a1c14", "#6a2c1e", "#8a3c26", "#a44e30", "#bc6640", "#d08456"]
    mortar = "#4a3830"
    t = Tex(W, H, mortar)
    for row in range(H // 4):
        y = row * 4
        off = 0 if row % 2 == 0 else 4
        for b in range(-1, W // 8 + 1):
            x = b * 8 + off
            c = r.choice([2, 3, 3, 3, 4])
            t.rect(x, y, x + 7, y + 3, tones[c])
            for xx in range(x, x + 7):
                t.put(xx, y, tones[min(5, c + 1)])
            if r.random() < 0.2:
                t.put(x + r.randint(1, 5), y + 1, tones[c - 1])
    plinth(t, r, STONE, 6)
    eave_shadow(t)
    return t


def roof_tile(seed):
    r = random.Random(seed)
    tones = ["#3a1410", "#64241a", "#8a3422", "#a8462c", "#c25c38", "#d67a4c"]
    t = Tex(32, 32, tones[2])
    for row in range(4):
        y = row * 8
        off = 0 if row % 2 == 0 else 4
        for b in range(-1, 5):
            x = b * 8 + off
            c = r.choice([2, 3, 3, 3, 4])
            t.rect(x, y, x + 8, y + 8, tones[c])
            for yy in range(8):
                t.put(x, y + yy, tones[c - 1])
            for xx in range(1, 8):
                t.put(x + xx, y, tones[min(5, c + 1)] if xx < 7 else tones[c])
            # the tile's rounded lower lip with the shadow it casts on the row below
            for xx in range(8):
                t.put(x + xx, y + 7, tones[1] if 0 < xx < 7 else tones[c - 1])
            t.put(x + 1, y + 6, tones[c - 1]); t.put(x + 6, y + 6, tones[c - 1])
            if r.random() < 0.3:
                t.put(x + r.randint(2, 5), y + r.randint(3, 5), tones[c - 1])
    return t


def roof_shingle(seed):
    r = random.Random(seed)
    tones = ["#241810", "#3e2c1c", "#584028", "#705434", "#8a6a44", "#a28456"]
    t = Tex(32, 32, tones[2])
    for row in range(5):
        y = row * 6 + (row // 3)
        x = -r.randint(0, 3)
        while x < 32:
            w = r.choice([3, 4, 4, 5])
            c = r.choice([2, 3, 3, 4])
            t.rect(x, y, x + w, y + 7, tones[c])
            for yy in range(7):
                t.put(x, y + yy, tones[c - 1])
            for xx in range(1, w):
                t.put(x + xx, y, tones[min(5, c + 1)])
                t.put(x + xx, y + 6, tones[0])
            if r.random() < 0.3:
                t.put(x + 1, y + r.randint(2, 4), tones[c - 1])
            x += w
    return t


def roof_thatch(seed):
    r = random.Random(seed)
    tones = ["#4a3a18", "#6e5a24", "#907a34", "#b09a48", "#c8b45e", "#dcca7a"]
    t = Tex(32, 32, tones[3])
    for _ in range(260):   # straws running down the slope
        x, y, ln = r.randrange(32), r.randrange(32), r.randint(2, 6)
        c = r.choice([tones[2], tones[2], tones[4], tones[4], tones[5], tones[1]])
        for k in range(ln):
            if y + k < 32:
                t.put(x, (y + k), c)
    for by in (9, 20, 31):   # the layers' ragged lower edges
        for x in range(32):
            d = r.choice([0, 0, 1])
            t.put(x, (by + d) % 32, tones[0])
            t.put(x, (by + d - 1) % 32, tones[1])
            t.put(x, (by + d + 1) % 32, tones[5])
    return t


def door(seed):
    r = random.Random(seed)
    wd = ["#22140c", "#3e2816", "#5a3c20", "#76522c", "#8e683a"]
    iron = ["#1c1c20", "#44464c", "#70747c"]
    t = Tex(16, 32, wd[0])
    t.rect(1, 1, 15, 32, wd[1])          # the frame
    t.rect(2, 2, 14, 32, wd[0])
    t.rect(3, 3, 13, 32, wd[3])          # the leaf
    for x in (5, 8, 11):                 # boards
        for y in range(3, 32):
            t.put(x, y, wd[2])
    for y in range(3, 32):
        t.put(3, y, wd[4])
        if r.random() < 0.2:
            t.put(r.choice([4, 6, 7, 9, 10, 12]), y, wd[2])
    for by in (7, 24):                   # iron bands
        t.rect(3, by, 13, by + 2, iron[1])
        t.rect(3, by, 13, by + 1, iron[2])
        for x in (4, 8, 12):
            t.put(x, by + 1, iron[0])
    t.rect(11, 15, 13, 18, iron[1])      # the handle
    t.put(11, 15, iron[2])
    for x in range(1, 15):               # the lintel's shadow
        t.put(x, 3, wd[0])
    # the top corners rounded
    for x, y in ((1, 1), (14, 1), (0, 0), (15, 0)):
        t.p[y][x] = (0, 0, 0, 0)
    t.p[0] = [(0, 0, 0, 0) if x in (0, 15) else t.p[0][x] for x in range(16)]
    return t


def window(seed, shutters=True):
    wd = ["#22140c", "#3e2816", "#5a3c20", "#76522c", "#8e683a"]
    gl = ["#16222e", "#243c50", "#3a5c74", "#7aa6c0"]
    sh = ["#1e3a2a", "#2e5a3c", "#3e7a50", "#58966a"]
    t = Tex(20, 16, "#000000")
    t.p = [[(0, 0, 0, 0)] * 20 for _ in range(16)]
    t.rect(4, 1, 16, 14, wd[0])          # the frame
    t.rect(5, 2, 15, 13, wd[3])
    t.rect(6, 3, 14, 12, gl[1])          # the panes
    t.rect(6, 3, 14, 5, gl[0])
    for k in range(3):                   # a glint
        t.put(7 + k, 9 - k, gl[3], wrap=False)
    t.rect(9, 3, 11, 12, wd[2])          # the cross
    t.rect(6, 7, 14, 8, wd[2])
    t.rect(3, 13, 17, 15, wd[4])         # the sill
    t.rect(3, 14, 17, 15, wd[1])
    if shutters:
        for x0 in (0, 16):
            t.rect(x0, 1, x0 + 4, 14, sh[1])
            for y in range(2, 14, 2):
                t.rect(x0, y, x0 + 4, y + 1, sh[2])
            for y in range(1, 14):
                t.put(x0 if x0 == 0 else x0 + 3, y, sh[0], wrap=False)
            t.rect(x0, 1, x0 + 4, 2, sh[3])
    return t


def post_wood(seed):
    """a corner post: a dark squared timber, 4 px wide"""
    r = random.Random(seed)
    wd = ["#22140c", "#3a2414", "#523420", "#6a462a"]
    t = Tex(4, H, wd[2])
    for y in range(H):
        t.put(0, y, wd[0], wrap=False)
        t.put(3, y, wd[1], wrap=False)
        t.put(1, y, wd[3] if r.random() < 0.8 else wd[2], wrap=False)
        if r.random() < 0.12:
            t.put(2, y, wd[1], wrap=False)
    for x in range(4):
        t.put(x, 0, wd[0], wrap=False)
        t.put(x, H - 1, wd[0], wrap=False)
    return t


def quoin(seed):
    """corner stones: long and short blocks in turn, the rest clear"""
    r = random.Random(seed)
    t = Tex(7, H, "#000000")
    t.p = [[(0, 0, 0, 0)] * 7 for _ in range(H)]
    y, k = 0, 0
    while y < H:
        h = r.choice([5, 6, 6, 7])
        w = 7 if k % 2 == 0 else 5
        c = r.choice(STONE[2:4])
        t.rect(0, y, w, min(H, y + h), c)
        for x in range(w):
            t.put(x, y, STONE[4], wrap=False)
            t.put(x, min(H, y + h) - 1, STONE[0], wrap=False)
        for yy in range(y, min(H, y + h)):
            t.put(w - 1, yy, STONE[1], wrap=False)
            t.put(0, yy, STONE[0], wrap=False)
        y += h
        k += 1
    return t


def chimney(seed, tones=None):
    """a chimney's face: a cap on top, courses below; 10 px wide (0.6 m)"""
    r = random.Random(seed)
    tones = tones or STONE
    t = Tex(10, 32, tones[2])
    for row in range(8):
        y = row * 4
        off = 0 if row % 2 == 0 else 3
        for b in range(-1, 3):
            x = b * 5 + off
            c = r.choice(tones[1:4])
            t.rect(x, y, x + 5, y + 4, c)
            for yy in range(4):
                t.put(x, y + yy, tones[0])
            for xx in range(5):
                t.put(x + xx, y + 3, tones[0])
    for y in range(32):
        t.put(0, y, tones[0], wrap=False)
        t.put(9, y, tones[0], wrap=False)
    t.rect(0, 0, 10, 3, tones[3])      # the cap
    for x in range(10):
        t.put(x, 0, tones[4], wrap=False)
        t.put(x, 3, tones[0], wrap=False)
    return t


BRICK = ["#3a1810", "#6a2c1c", "#8a3c26", "#a85034", "#c06a48"]


def main():
    items = [
        ("log", log_wall(11)), ("log2", log_wall(12)),
        ("plank", plank_wall(21)),
        ("daub", daub_wall(31)), ("daub2", daub_wall(32)),
        ("stone", stone_wall(41)), ("stone2", stone_wall(42)),
        ("brick", brick_wall(51)),
        ("roof_tile", roof_tile(61)), ("roof_shingle", roof_shingle(62)), ("roof_thatch", roof_thatch(63)),
        ("door", door(71)), ("window", window(72)), ("window_plain", window(73, shutters=False)),
        ("post_wood", post_wood(81)), ("quoin", quoin(82)),
        ("chimney_stone", chimney(91)), ("chimney_brick", chimney(92, BRICK)),
    ]
    for name, t in items:   # a covering is stored twice down, so a slope's stretch of it never leaves the sprite
        if name.startswith("roof_"):
            t.p = [row[:] for row in t.p] + [row[:] for row in t.p]
            t.h *= 2
    aw = 1 + sum(t.w + 1 for _, t in items)
    ah = 2 + max(t.h for _, t in items)
    atlas = Image.new("RGBA", (aw, ah), (0, 0, 0, 0))
    rects = {}
    x = 1
    for name, t in items:
        atlas.paste(t.img(), (x, 1))
        rects[name] = {"x": x, "y": 1, "w": t.w, "h": t.h}
        x += t.w + 1
    atlas.save(os.path.join(OUT, "build_mats.png"))
    data = {
        "_doc": "LR-180: пиксельные материалы процедурных построек 3D-вида 2D-клиента (window2d.cpp drawWallBox / drawRoofSolid). Сгенерировано tools/content_gen/gen_build_mats_2d.py: правьте там и перезапустите. Стены и крыши строятся геометрией по плану дома, на них ложатся эти текстуры (16 px на метр). materials: материал стены → варианты панели лица 2x3 м (faces; вариант выбирается по дому), top — цвет среза стены сверху, roof — покрытие крыши по умолчанию для домов из этого материала, gable — чем зашит фронтон двускатной крыши (если не задано, тем же материалом). pieces: по подстроке в имени детали стройки (piece) выбирается материал, default — если ничего не подошло. openings: дверь и окно — картинка и её размер на стене в метрах (w_m, h_m), sill_m — высота низа окна. Покрытия крыш (roof_*) 2x2 м, ряды идут вдоль карниза; в атласе лежат дважды по высоте (для бесшовного повтора по скату). LR-181: post — угловой столб/угловые камни на концах стен, chimney — кладка трубы; openings.window.plain — окно без ставен для доли домов plain_share; covers — цвета конька/рёбер (ridge), ендов (valley) и карнизной доски (fascia) по покрытию; details — толщина конька и рёбер в арт-пикселях, tint — разброс яркости крыш по домам, eave_shade* — тень свеса на стене под крышей (высота в метрах и сила), foot_shade* — затемнение земли у подножия стены; chimney — доля домов с трубой, её ширина, высота над скатом и отступ от конька, дым. side_light — яркость граней по сторонам света (юг, восток, север, запад). Правка подхватывается без пересборки.",
        "image": "build_mats.png",
        "px_per_m": 16,
        "materials": {
            "log": {"faces": ["log", "log2"], "top": "#6a4426", "roof": "roof_shingle", "gable": "plank", "post": "post_wood", "chimney": "chimney_stone"},
            "plank": {"faces": ["plank"], "top": "#74502e", "roof": "roof_shingle", "post": "post_wood", "chimney": "chimney_stone"},
            "daub": {"faces": ["daub", "daub2"], "top": "#573a22", "roof": "roof_thatch", "gable": "plank", "post": "post_wood", "chimney": "chimney_stone"},
            "stone": {"faces": ["stone", "stone2"], "top": "#726c62", "roof": "roof_tile", "post": "quoin", "chimney": "chimney_brick"},
            "brick": {"faces": ["brick"], "top": "#8a3c26", "roof": "roof_tile", "post": "quoin", "chimney": "chimney_brick"},
        },
        "pieces": {"default": "log", "log": "log", "plank": "plank", "wattle": "daub", "daub": "daub", "stone": "stone", "brick": "brick"},
        "openings": {
            "door": {"sprite": "door", "w_m": 1.0, "h_m": 2.0},
            "window": {"sprite": "window", "w_m": 1.25, "h_m": 1.0, "sill_m": 1.0, "plain": "window_plain", "plain_share": 0.35},
        },
        "covers": {
            "roof_tile": {"ridge": "#d67a4c", "valley": "#4a1a12", "fascia": "#5a2a1a", "finial": "knob"},
            "roof_shingle": {"ridge": "#a28456", "valley": "#241810", "fascia": "#3e2c1c", "finial": "cross"},
            "roof_thatch": {"ridge": "#e6d68a", "valley": "#4a3a18", "fascia": "#6e5a24", "finial": "cross"},
        },
        "details": {"ridge_px": 3, "hip_px": 2, "cap_outline_px": 1, "edge_px": 1, "fascia_m": 0.24, "verge_board": 1.7, "slope_grade": 0.22, "back_shade": 0.58, "normal_light": 1.1, "finial_m": 0.28, "tint": 0.07,
                    "eave_shade_m": 0.4, "eave_shade": 0.28, "foot_shade_m": 0.3, "foot_shade": 0.2,
                    "chimney": {"share": 0.9, "w_m": 0.75, "rise_m": 1.3, "off_ridge_m": 0.9, "smoke": True, "smoke_puffs": 5, "smoke_rise_m": 2.6, "smoke_colour": "#e8e4dc"}},
        "side_light": {"south": 1.0, "east": 0.8, "north": 0.62, "west": 0.9},
        "sprites": rects,
    }
    with open(os.path.join(OUT, "build_mats.json"), "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("wrote build_mats.png", atlas.size, "and build_mats.json,", len(rects), "sprites")


if __name__ == "__main__":
    main()
