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
                     " двускатной крыши (knob, cross, none); details: cap_outline_px обводка конька и рёбер, edge_px линии по краям ската, fascia_m высота карнизной"
                     " доски, verge_board во сколько ветровая доска светлее, slope_grade тон ската от свеса к коньку, finial_m высота навершия, back_shade тон ската, уходящего от зрителя."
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
        items.append((f"{s}_curb", curb_strip(CURBS[s], SETS.index(s) + 185)))
        ent = {"floor": f"{s}_floor", "column": COLUMNS[s], "curb": CURBS[s], "curb_pic": f"{s}_curb"}
        for k in ("a", "b", "c"):
            mode, roof = WALLS[s][k]
            t = load("out2", s, f"wall_{k}.png")
            items.append((f"{s}_wall_{k}", panel(t, mode)))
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
