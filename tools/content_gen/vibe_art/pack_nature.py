#!/usr/bin/env python3
"""LR-184: the nature sheets (raw3/nature_*.png, drawn with codex) cut to the game's grid and
packed: content/sprites_2d/nature_art.png/.json. A thing's height is given in metres (THINGS),
its width follows the picture. The json also carries the scatter rules and the upright sprites
of the sim's things by the belt's set (the window lays them over nature2d.json).
python3 tools/content_gen/vibe_art/pack_nature.py      (needs Pillow, numpy, scipy)"""
import json
import numpy as np, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from slice import PX, quant, blobs  # noqa: E402
from pack import atlas, SPR  # noqa: E402
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
RAW = os.path.join(HERE, "raw3")
# sheet -> the things in reading order: name, height in metres
THINGS = {
    "mediterranean": [("olive_old", 5.0), ("olive_young", 3.6), ("cypress", 7.0), ("stone_pine", 7.0), ("laurel", 3.2), ("fig", 4.0),
                      ("vine", 2.0), ("oleander", 1.8), ("myrtle", 1.3), ("agave", 1.0), ("thyme", 0.55), ("boulder", 1.2)],
    "nile": [("date_palm", 8.0), ("doum_palm", 6.0), ("sycomore", 6.0), ("acacia", 5.0), ("tamarisk", 3.2), ("papyrus", 2.1),
             ("reed", 1.8), ("lotus", 0.5), ("henna", 1.3), ("thornbush", 1.0), ("boulder", 1.2), ("mound", 1.0)],
    "forest": [("oak", 7.0), ("birch", 7.0), ("spruce", 8.0), ("pine", 8.0), ("linden", 6.5), ("rowan", 4.2),
               ("hazel", 2.6), ("raspberry", 1.3), ("fern", 0.8), ("stump", 0.8), ("log", 0.8), ("boulder", 1.2)],
    "north": [("spruce_snow", 7.0), ("pine_gnarled", 5.0), ("dwarf_birch", 1.5), ("juniper", 2.0), ("bare_tree", 5.0), ("heather", 0.7),
              ("lingon", 0.5), ("moss_stones", 0.5), ("boulder", 1.2), ("runestone", 1.8), ("snowdrift", 0.7), ("ice", 1.5)],
    "steppe": [("feather_big", 0.9), ("feather_small", 0.6), ("wormwood", 0.7), ("tumbleweed", 0.7), ("elm", 5.5), ("rosehip", 1.4),
               ("tulips", 0.45), ("thistle", 0.9), ("stone_baba", 1.8), ("kurgan_stone", 1.2), ("dead_tree", 4.0), ("ox_skull", 0.5)],
    "mountain": [("crag_big", 3.6), ("crag_small", 2.0), ("rock_pile", 1.2), ("spire", 4.6), ("crag_snow", 3.6), ("pine", 4.0),
                 ("juniper", 2.5), ("edelweiss", 0.45), ("scree", 0.6), ("boulder", 1.2), ("crystals", 1.2), ("snag", 1.2)],
}
N = lambda sheet, *names: [f"na_{sheet}_{n}" for n in names]
M, NI, F, NO, S, MT = "mediterranean", "nile", "forest", "north", "steppe", "mountain"
OLD_TUFTS = ["up_tuft1", "up_tuft2", "up_tuft3"]
# the scatter by ground: pick = anywhere, sets = by the belt's set of the place
SCATTER = {
    "grass": [
        {"pick": OLD_TUFTS, "n": 90, "clump": 0.5},
        {"pick": ["up_tuft_tall"], "n": 22, "clump": 0.8},
        {"pick": ["up_flowers_y", "up_flowers_w", "up_flowers_r"], "n": 16, "clump": 0.9},
        {"pick": N(F, "raspberry", "hazel", "fern"), "n": 9, "clump": 0.7,
         "sets": {"hellenic": N(M, "myrtle", "oleander", "thyme", "agave", "thyme"), "nilotic": N(NI, "henna", "thornbush"),
                  "mesopotamian": N(NI, "henna", "thornbush", "tamarisk"), "norse": N(NO, "heather", "juniper", "lingon", "dwarf_birch"),
                  "steppe": N(S, "wormwood", "feather_big", "feather_small", "thistle", "tulips", "tumbleweed", "feather_big")}},
        {"pick": N(F, "boulder", "stump"), "n": 4, "clump": 0.3,
         "sets": {"hellenic": N(M, "boulder"), "nilotic": N(NI, "boulder", "mound"), "mesopotamian": N(NI, "boulder", "mound"),
                  "norse": N(NO, "boulder", "moss_stones", "runestone"), "steppe": N(S, "kurgan_stone", "ox_skull", "stone_baba")}},
        {"pick": N(F, "oak", "birch", "linden", "rowan"), "n": 4, "clump": 0.85, "shadow": True,
         "sets": {"hellenic": N(M, "olive_old", "olive_young", "cypress", "stone_pine", "laurel", "fig", "olive_old"),
                  "nilotic": N(NI, "date_palm", "doum_palm", "acacia", "sycomore", "tamarisk"),
                  "mesopotamian": N(NI, "date_palm", "tamarisk", "acacia"),
                  "norse": N(NO, "pine_gnarled") + N(F, "spruce", "pine", "birch"), "steppe": N(S, "elm", "dead_tree", "rosehip")}},
        {"pick": N(MT, "boulder", "rock_pile"), "n": 1.2, "clump": 0.4, "slope_min": 0.12},
    ],
    "meadow": [
        {"pick": OLD_TUFTS + ["up_tuft_tall"], "n": 130, "clump": 0.5},
        {"pick": ["up_flowers_y", "up_flowers_w", "up_flowers_r", "up_flowers_v"], "n": 45, "clump": 0.9},
        {"pick": N(F, "raspberry", "fern"), "n": 5, "clump": 0.7,
         "sets": {"hellenic": N(M, "thyme", "myrtle", "oleander"), "nilotic": N(NI, "henna", "reed"), "norse": N(NO, "heather", "lingon"),
                  "steppe": N(S, "tulips", "feather_big", "feather_small", "wormwood", "thistle")}},
        {"pick": N(F, "boulder"), "n": 2, "clump": 0.3, "sets": {"hellenic": N(M, "boulder"), "steppe": N(S, "kurgan_stone")}},
    ],
    "forest": [
        {"pick": N(F, "oak", "birch", "spruce", "pine", "linden", "rowan", "oak"), "n": 55, "clump": 0.6, "shadow": True,
         "sets": {"hellenic": N(M, "stone_pine", "cypress", "olive_old", "laurel", "stone_pine") + N(F, "oak"),
                  "nilotic": N(NI, "sycomore", "acacia", "date_palm", "tamarisk", "doum_palm"),
                  "mesopotamian": N(NI, "date_palm", "tamarisk", "acacia", "sycomore"),
                  "norse": N(F, "spruce", "pine", "spruce", "birch") + N(NO, "pine_gnarled"), "steppe": N(S, "elm") + N(F, "birch", "oak")}},
        {"pick": N(F, "hazel", "rowan"), "n": 14, "clump": 0.6, "shadow": True,
         "sets": {"hellenic": N(M, "laurel", "fig", "oleander"), "nilotic": N(NI, "tamarisk", "henna"), "norse": N(NO, "juniper", "dwarf_birch"),
                  "steppe": N(S, "rosehip")}},
        {"pick": N(F, "fern", "fern") + ["up_tuft_dark"], "n": 90, "clump": 0.5,
         "sets": {"hellenic": N(M, "thyme", "myrtle") + ["up_tuft_dark"], "nilotic": ["up_tuft_dry", "up_tuft_dark"], "steppe": N(S, "feather_small") + ["up_tuft_dark"]}},
        {"pick": N(F, "raspberry", "hazel"), "n": 16, "clump": 0.6,
         "sets": {"hellenic": N(M, "myrtle", "oleander"), "nilotic": N(NI, "henna", "thornbush"), "norse": N(NO, "heather", "lingon")}},
        {"pick": N(F, "stump", "log", "boulder"), "n": 7, "clump": 0.3,
         "sets": {"hellenic": N(M, "boulder") + N(F, "stump"), "nilotic": N(NI, "boulder", "mound"), "norse": N(NO, "boulder", "moss_stones") + N(F, "log", "stump")}},
    ],
    "marsh": [
        {"pick": ["up_reed1", "up_reed2"], "n": 110, "clump": 0.85, "sets": {"nilotic": N(NI, "papyrus", "reed", "reed"), "mesopotamian": N(NI, "reed", "papyrus")}},
        {"pick": ["up_tuft_dark", "up_tuft_tall"], "n": 70, "clump": 0.5, "sets": {"nilotic": N(NI, "lotus") + ["up_tuft_dark"]}},
        {"pick": ["up_bush2"], "n": 5, "clump": 0.6, "sets": {"nilotic": N(NI, "tamarisk")}},
    ],
    "sand": [
        {"pick": ["up_pebbles1", "up_pebbles2", "up_rock1"], "n": 12, "clump": 0.4},
        {"pick": ["up_tuft_dry", "up_shrub_dry"], "n": 14, "clump": 0.8, "sets": {"nilotic": N(NI, "thornbush") + ["up_tuft_dry"], "steppe": N(S, "tumbleweed", "wormwood")}},
        {"pick": N(NI, "boulder", "mound"), "n": 2, "clump": 0.4},
        {"pick": N(NI, "date_palm", "doum_palm", "acacia"), "n": 1.5, "clump": 0.95, "shadow": True, "sets": {"hellenic": N(M, "agave", "boulder"), "steppe": N(S, "dead_tree")}},
    ],
    "dirt": [
        {"pick": ["up_pebbles1", "up_pebbles2"], "n": 10, "clump": 0.3},
        {"pick": ["up_tuft_dry"], "n": 12, "clump": 0.6},
    ],
    "rock": [
        {"pick": ["up_rock1", "up_rock2", "up_rock3", "up_pebbles1", "up_pebbles2"], "n": 55, "clump": 0.4},
        {"pick": N(MT, "boulder", "rock_pile", "scree", "crag_small"), "n": 22, "clump": 0.5, "shadow": True},
        {"pick": N(MT, "crag_big", "spire", "crag_small"), "n": 6, "clump": 0.7, "slope_min": 0.5, "shadow": True},
        {"pick": N(MT, "pine", "juniper", "snag"), "n": 7, "clump": 0.8, "slope_max": 0.9, "shadow": True},
        {"pick": N(MT, "edelweiss") + ["up_tuft_dry", "up_shrub_dry"], "n": 24, "clump": 0.7},
        {"pick": N(MT, "crystals"), "n": 0.4, "clump": 0.9},
    ],
    "snow": [
        {"pick": ["up_rock_snow"], "n": 18, "clump": 0.5},
        {"pick": N(MT, "crag_snow") + N(NO, "ice", "snowdrift", "boulder"), "n": 8, "clump": 0.5, "shadow": True},
        {"pick": N(NO, "spruce_snow"), "n": 1.5, "clump": 0.9, "slope_max": 0.6, "shadow": True},
    ],
}
# the sim's things standing upright: type -> sprites; by the set
TALL = {"tree": N(F, "oak", "birch", "linden"), "pine_tree": N(F, "spruce", "pine"), "fruit_tree": N(F, "rowan"), "oak_grove": N(F, "oak", "linden"),
        "berry_bush": N(F, "raspberry"), "hazel_thicket": N(F, "hazel"), "bee_tree": N(F, "linden")}
TALL_SETS = {
    "hellenic": {"tree": N(M, "olive_old", "olive_young", "cypress"), "pine_tree": N(M, "stone_pine", "cypress"), "fruit_tree": N(M, "fig", "olive_young"),
                 "oak_grove": N(M, "olive_old", "laurel"), "berry_bush": N(M, "myrtle"), "hazel_thicket": N(M, "oleander")},
    "nilotic": {"tree": N(NI, "sycomore", "acacia", "doum_palm"), "pine_tree": N(NI, "tamarisk"), "fruit_tree": N(NI, "date_palm"),
                "oak_grove": N(NI, "sycomore"), "berry_bush": N(NI, "henna"), "hazel_thicket": N(NI, "thornbush")},
    "mesopotamian": {"tree": N(NI, "tamarisk", "acacia"), "fruit_tree": N(NI, "date_palm"), "oak_grove": N(NI, "date_palm", "sycomore")},
    "norse": {"tree": N(F, "birch", "pine") + N(NO, "pine_gnarled"), "fruit_tree": N(F, "rowan"), "berry_bush": N(NO, "lingon", "heather"), "hazel_thicket": N(NO, "juniper")},
    "steppe": {"tree": N(S, "elm"), "pine_tree": N(S, "elm", "dead_tree"), "fruit_tree": N(S, "rosehip"), "berry_bush": N(S, "rosehip"), "hazel_thicket": N(S, "wormwood")},
}


# LR-184: the thick grass. Tufts are drawn here in tones of white (dark at the foot, light at the
# tips) and coloured in the window by the ground's own tones, so one set serves every land.
GRASS_VARIANTS = 8
GRASS = {
    "per_m2": 5, "px_per_m": 16, "min_px_per_m": 12, "sprites": [f"gr_{k}" for k in range(GRASS_VARIANTS)],
    "wind": {"sway_m": 0.05, "sway_hz": 0.45, "gust_m": 0.16, "gust_speed_m": 3.0, "gust_scale_m": 7.0, "dir": [1.0, 0.35]},
    "bend": {"radius_m": 0.75, "push_m": 0.26, "squash": 0.5},
    "grounds": {
        "grass": {"k": 1.0, "colours": ["#519334", "#66a83c", "#7fbc48", "#66a83c"]},
        "meadow": {"k": 1.15, "colours": ["#6aa63c", "#86ba48", "#a8cc58", "#86ba48", "#c2cf62"]},
        "forest": {"k": 0.5, "colours": ["#346c2c", "#438234", "#55963c"]},
        "marsh": {"k": 0.8, "colours": ["#50723a", "#688644", "#829a50"]},
    },
    "sets": {"steppe": {"grass": {"k": 1.1, "colours": ["#8aa246", "#a8b254", "#c8c268", "#d8cc7a"]}, "meadow": {"k": 1.2, "colours": ["#a8b254", "#c8c268", "#dcd084"]}},
             "nilotic": {"grass": {"k": 0.8, "colours": ["#6a9a38", "#86ac44", "#a4be54"]}},
             "mesopotamian": {"grass": {"k": 0.7, "colours": ["#7a9a3c", "#98ac4a", "#b4b85a"]}},
             "hellenic": {"grass": {"k": 0.9, "colours": ["#5c9636", "#78aa40", "#96bc50", "#b0c060"]}},
             "norse": {"grass": {"k": 0.9, "colours": ["#4a8238", "#5c9644", "#74a852"]}}},
}


def tuft(k):
    """a tuft of blades, 12 x 11 px at 16 px a metre: every blade a 1 px curve from the foot, lighter upward"""
    import random
    rnd = random.Random(1840 + k)
    W, H = 12, 11
    a = np.zeros((H, W, 4), dtype=np.uint8)
    tall = k % 4 == 3
    blades = []
    for i in range(rnd.randint(5, 7)):
        x0 = 5.5 + rnd.uniform(-3.0, 3.0)
        ln = rnd.uniform(4.5, 7.0) * (1.4 if tall else 1.0)
        lean = (x0 - 5.5) * rnd.uniform(0.3, 0.9) + rnd.uniform(-1.2, 1.2)
        blades.append((ln, x0, lean, rnd.choice([0.86, 0.93, 1.0])))
    blades.sort()
    for ln, x0, lean, tone in reversed(blades):   # the long ones behind, the short in front
        ln = min(ln, H - 1)
        for y in range(int(round(ln)) + 1):
            t = y / max(1.0, ln)
            x = int(round(x0 + lean * t * t))
            if not (0 <= x < W):
                continue
            v = [0.5, 0.64, 0.8, 1.0][min(3, int(t * 3.6))] * tone
            a[H - 1 - y, x] = (int(255 * v),) * 3 + (255,)
    return Image.fromarray(a, "RGBA")


def main():
    items = []
    for sheet, things in THINGS.items():
        got = blobs(os.path.join(RAW, f"nature_{sheet}.png"), [n for n, _ in things], min_area=1500)
        hm = dict(things)
        for name, im in got:
            h = max(4, round(hm[name] * PX))
            w = max(4, round(im.width * h / im.height))
            items.append((f"na_{sheet}_{name}", quant(im.resize((w, h), Image.Resampling.BOX), 28)))
    for k in range(GRASS_VARIANTS):
        items.append((f"gr_{k}", tuft(k)))
    im, rects = atlas(items, 2048)
    im.save(os.path.join(SPR, "nature_art.png"))
    names = set(rects)
    for g, rules in SCATTER.items():
        for r in rules:
            for lst in [r["pick"]] + list(r.get("sets", {}).values()):
                for n in lst:
                    assert n in names or n.startswith("up_"), n
    doc = ("LR-184: природа пиксель-артом по поясам сеттинга (исходники нарисованы через codex, tools/content_gen/vibe_art/raw3; сборка pack_nature.py, правьте там)."
           " sprites: картинки в nature_art.png, px_per_m пикселей на метр, вещь стоит на середине нижней строки."
           " scatter_ground заменяет россыпь nature2d.json по землям: у правила pick — что растёт везде, sets — что растёт в поясе"
           " (набор ближайшего поселения, как у построек: build_mats.json style_sets); остальные поля как в nature2d.json."
           " tall / tall_sets: какими картинками стоят объекты сима по типу (и по набору). Имена up_* — прежние спрайты nature2d.json."
           " grass: густая трава: per_m2 пучков на квадратный метр (умножается на k земли), sprites — пучки gr_* в тонах белого, красятся цветами земли"
           " (grounds: земля сима -> k и colours; sets: то же по набору пояса); ниже min_px_per_m пикселей на метр трава не рисуется;"
           " wind: качание (sway_m, sway_hz) и порывы, бегущие по полю (gust_m, gust_speed_m, gust_scale_m, dir);"
           " bend: под ногами в радиусе radius_m трава отклоняется на push_m и приседает на долю squash.")
    with open(os.path.join(SPR, "nature_art.json"), "w", encoding="utf-8") as f:
        json.dump({"_doc": doc, "image": "nature_art.png", "px_per_m": PX, "scatter_ground": SCATTER, "tall": TALL, "tall_sets": TALL_SETS, "grass": GRASS, "sprites": rects},
                  f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("nature_art", im.size, len(rects))


if __name__ == "__main__":
    main()
