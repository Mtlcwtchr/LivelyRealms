#!/usr/bin/env python3
"""LR-184: the nature sheets (raw3/nature_*.png, drawn with codex) cut to the game's grid and
packed: content/sprites_2d/nature_art.png/.json. A thing's height is given in metres (THINGS),
its width follows the picture. The json also carries the scatter rules and the upright sprites
of the sim's things by the belt's set (the window lays them over nature2d.json).
python3 tools/content_gen/vibe_art/pack_nature.py      (needs Pillow, numpy, scipy)"""
import json
import zlib
import numpy as np, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from slice2 import grid_things  # noqa: E402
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
# LR-200: every thing of the land the sim keeps stands as a picture of the land (no 16 px stand-ins, the «ясень» circle):
# the species trees, sources, deposits and the things content/world/nature.json makes of the scatter's pictures
TALL.update({
    "oak_tree": N(F, "oak"), "ash_tree": N(F, "linden", "oak"), "birch_tree": N(F, "birch"), "linden_tree": N(F, "linden"),
    "yew_tree": N(F, "spruce"), "willow_stand": N(F, "hazel"), "deadwood": N(F, "log") + N(MT, "snag"), "tree_stump": N(F, "stump"),
    "olive_grove": N(M, "olive_old", "olive_young"), "fig_tree": N(M, "fig"), "date_palm": N(NI, "date_palm"), "wild_palm": N(NI, "date_palm", "doum_palm"),
    "wild_fruit_tree": N(F, "rowan"), "grapevine": N(M, "vine"), "hop_vine": N(M, "vine"),
    "shrub": N(F, "hazel"), "reed_bed": N(NI, "reed", "papyrus") + ["up_reed1", "up_reed2"],
    "grass_patch": ["up_tuft_tall", "up_tuft1", "up_tuft2"], "wild_grass": ["up_tuft_tall", "up_tuft1"], "hay_meadow": ["up_tuft_tall", "up_tuft_dry"],
    "wild_hemp": ["up_tuft_tall"], "nettle_patch": ["up_tuft_dark"], "wild_greens_patch": ["up_tuft_dark", "up_fern1"], "herb_patch": N(F, "fern"),
    "root_patch": N(F, "fern"), "mushroom_glade": N(F, "fern"), "ramsons": N(F, "fern"), "hemlock_stand": ["up_tuft_tall"],
    "hellebore_patch": ["up_flowers_v"], "poppy_patch": ["up_flowers_r"], "yarrow_patch": ["up_flowers_w"],
    "silphium_patch": ["up_flowers_y"], "wormwood_steppe": N(S, "wormwood"),
    "boulder": N(F, "boulder") + N(MT, "boulder"), "loose_stones": ["up_rock1", "up_rock2", "up_pebbles1"], "rock_outcrop": N(MT, "crag_small"),
    "flint_scree": N(MT, "scree"), "limestone_outcrop": N(MT, "rock_pile"), "copper_vein": N(MT, "rock_pile"), "bog_ore_bed": N(NO, "moss_stones"),
    "peat_bog": ["up_tuft_dark"], "sand_bar": ["up_pebbles2"], "natron_flat": ["up_pebbles1"], "salt_spring": ["up_pebbles2"],
})
TALL_SETS = {
    "hellenic": {"tree": N(M, "olive_old", "olive_young", "cypress"), "pine_tree": N(M, "stone_pine", "cypress"), "fruit_tree": N(M, "fig", "olive_young"),
                 "oak_grove": N(M, "olive_old", "laurel"), "berry_bush": N(M, "myrtle"), "hazel_thicket": N(M, "oleander")},
    "nilotic": {"tree": N(NI, "sycomore", "acacia", "doum_palm"), "pine_tree": N(NI, "tamarisk"), "fruit_tree": N(NI, "date_palm"),
                "oak_grove": N(NI, "sycomore"), "berry_bush": N(NI, "henna"), "hazel_thicket": N(NI, "thornbush")},
    "mesopotamian": {"tree": N(NI, "tamarisk", "acacia"), "fruit_tree": N(NI, "date_palm"), "oak_grove": N(NI, "date_palm", "sycomore")},
    "norse": {"tree": N(F, "birch", "pine") + N(NO, "pine_gnarled"), "fruit_tree": N(F, "rowan"), "berry_bush": N(NO, "lingon", "heather"), "hazel_thicket": N(NO, "juniper")},
    "steppe": {"tree": N(S, "elm"), "pine_tree": N(S, "elm", "dead_tree"), "fruit_tree": N(S, "rosehip"), "berry_bush": N(S, "rosehip"), "hazel_thicket": N(S, "wormwood")},
}


# LR-185 (03.12, «всего подряд насрали»): groves with clearings between them, fewer and more mixed trees, a thinner
# undergrowth; the big umbrella pine is a rare one. clear_below: the grove's noise under it is a clearing;
# space_m: the crown's room; edge_m: the ground round a tree stays level (no crown hanging over a drop).
for _r in SCATTER["forest"]:
    if _r.get("shadow") and "oak" in _r["pick"][0]:
        _r.update(n=30, clump=1.0, clear_below=0.36, space_m=1.6)
        _r["sets"]["hellenic"] = N(M, "cypress", "olive_old", "olive_young", "laurel", "cypress", "olive_old") + N(F, "oak") + N(M, "stone_pine")
        _r["sets"]["norse"] = N(F, "spruce", "pine", "spruce", "birch", "spruce") + N(NO, "pine_gnarled")
    elif _r.get("shadow"):
        _r.update(n=9, clear_below=0.3)
    elif "fern" in _r["pick"][0]:
        _r.update(n=45)
    elif "raspberry" in _r["pick"][0]:
        _r.update(n=9)
for _r in SCATTER["grass"]:
    if _r.get("shadow"):
        _r.update(n=3, clump=1.0, clear_below=0.42, space_m=2.0)
        _r["sets"]["hellenic"] = N(M, "olive_old", "olive_young", "cypress", "laurel", "fig", "olive_old", "stone_pine")

# LR-185: where things may stand. The window scatters by the PAINTED land (rock and snow of the relief,
# not only the sim's ground), so trees keep to gentle ground and cliffs carry little.
for _g in ("grass", "meadow"):   # the thick grass took the place of the old tufts and flowers
    SCATTER[_g] = [r for r in SCATTER[_g] if not all(n.startswith(("up_tuft", "up_flowers")) for n in r["pick"])]
for _g, _rules in SCATTER.items():
    for _r in _rules:
        _r.setdefault("slope_max", 0.38 if _r.get("shadow") else 0.6)
SCATTER["rock"] = [
    {"pick": ["up_rock1", "up_rock2", "up_rock3", "up_pebbles1", "up_pebbles2"], "n": 30, "clump": 0.5, "slope_max": 1.1},
    {"pick": N(MT, "boulder", "rock_pile", "scree"), "n": 8, "clump": 0.7, "slope_max": 0.9, "shadow": True},
    {"pick": N(MT, "crag_small", "crag_big", "spire"), "n": 2, "clump": 0.9, "slope_max": 0.8, "shadow": True},
    {"pick": N(MT, "pine", "juniper", "snag"), "n": 3, "clump": 0.9, "slope_max": 0.75, "shadow": True},
    {"pick": N(MT, "edelweiss") + ["up_tuft_dry"], "n": 14, "clump": 0.8, "slope_max": 1.0},
    {"pick": N(MT, "crystals"), "n": 0.3, "clump": 0.9, "slope_max": 0.8},
]
SCATTER["snow"] = [
    {"pick": ["up_rock_snow"], "n": 8, "clump": 0.7, "slope_max": 0.6},
    {"pick": N(MT, "crag_snow"), "n": 1.5, "clump": 0.9, "slope_max": 0.5, "shadow": True},
    {"pick": N(NO, "ice"), "n": 0.6, "clump": 0.9, "slope_max": 0.4},
    {"pick": N(NO, "spruce_snow"), "n": 2, "clump": 0.95, "slope_max": 0.45, "shadow": True},
]

# LR-185: clusters by where a thing lies. where: flat (level ground away from slopes), foot (level ground under a
# slope or a cliff), slope (0.3..0.95 m a metre), cliff (steeper), any. A lattice of every_m metres gives the centres
# (chance of one in a cell), count members fall within radius_m: core in the middle, rim round it.
SCATTER["rock"] = [r for r in SCATTER["rock"] if r["pick"][0].startswith("up_") or "edelweiss" in r["pick"][0]]
SCATTER["snow"] = [r for r in SCATTER["snow"] if r["pick"][0].startswith("up_")]
for _g in ("grass", "meadow", "forest"):   # boulders come in clusters now
    SCATTER[_g] = [r for r in SCATTER[_g] if "boulder" not in r["pick"][0] and "rock_pile" not in r["pick"][0]]
GREEN = ["grass", "meadow", "forest"]

# LR-185 (03.12, «не вижу изменений»): the woods by density maps, not by a die a cell (window2d placeForest).
# A tree candidate a lattice cell of step_m (the crown's footprint), kept where a hash falls under
# density = the ground's density (grounds, softened round) x smoothstep(clear_lo, clear_hi, the groves' noise);
# no tree on a slope over slope_max or where the ground round it (edge_m) is not level.
# Heights: bands are fractions of the snow's height: low < b0 <= mid < b1 <= high < b2 <= krumm < b3, none above.
# A grove (grove_m) has a leading kind (lead), a second (second), the rest any of the band; young and small at the edge.
# Shrubs: on a lattice of shrubs.step_m, most at the border of wood and clearing (base + edge * 4d(1-d)).
FORESTS = {
    "step_m": 5.5, "jitter": 0.85, "grove_m": 28, "noise_m": 38, "clear_lo": 0.4, "clear_hi": 0.5,
    "slope_max": 0.6, "edge_m": 2.2, "size": [0.62, 1.12], "lead": 0.7, "second": 0.2,
    "grounds": {"forest": 1.0, "grass": 0.55, "meadow": 0.3},
    "bands": [0.4, 0.7, 0.9, 1.05],
    "shrubs": {"step_m": 1.9, "base": 0.08, "edge": 0.75, "near_tree_m": 1.4},
    # the woods' animals (animals2d.json): a home a step_m cell on the wood's ground (its glades too); they wander range_m round it
    "critters": {"step_m": 12, "chance": 0.6, "min_density": 0.3, "range_m": 7, "speed_mps": 0.9, "cycle_s": 16,
                 "sets": {"default": ["hare", "hare", "rabbit", "squirrel", "squirrel", "hedgehog", "fox", "badger", "roe_deer", "deer", "boar", "wolf", "bear"],
                          "hellenic": ["hare", "hare", "squirrel", "hedgehog", "fox", "roe_deer", "deer", "boar", "lynx"],
                          "nilotic": ["hare", "hare", "fox", "boar"],
                          "mesopotamian": ["hare", "hare", "fox", "boar"],
                          "norse": ["hare", "squirrel", "squirrel", "fox", "roe_deer", "moose", "boar", "wolf", "lynx", "bear"],
                          "steppe": ["hare", "hare", "rabbit", "fox", "badger", "roe_deer", "wolf"]}},
    "sets": {
        "default": {"low": N(F, "oak", "linden", "birch", "rowan"), "mid": N(F, "birch", "pine", "spruce", "oak"),
                    "high": N(F, "spruce", "pine"), "krumm": N(NO, "juniper", "dwarf_birch") + N(MT, "pine"),
                    "shrubs": N(F, "hazel", "raspberry")},
        "hellenic": {"low": N(M, "olive_old", "cypress", "laurel", "olive_young") + N(F, "oak"),
                     "mid": N(M, "stone_pine", "cypress") + N(F, "pine", "oak"), "high": N(F, "pine", "spruce"),
                     "krumm": N(MT, "juniper", "pine"), "shrubs": N(M, "myrtle", "oleander", "laurel")},
        "nilotic": {"low": N(NI, "date_palm", "sycomore", "acacia", "doum_palm"), "mid": N(NI, "acacia", "tamarisk", "sycomore"),
                    "high": N(NI, "tamarisk", "acacia"), "krumm": N(MT, "juniper"), "shrubs": N(NI, "henna", "thornbush")},
        "mesopotamian": {"low": N(NI, "date_palm", "tamarisk", "sycomore"), "mid": N(NI, "tamarisk", "acacia"),
                         "high": N(NI, "acacia"), "krumm": N(MT, "juniper"), "shrubs": N(NI, "henna", "thornbush")},
        "norse": {"low": N(F, "birch", "spruce", "pine"), "mid": N(F, "spruce", "pine") + N(NO, "pine_gnarled"),
                  "high": N(F, "spruce") + N(NO, "pine_gnarled"), "krumm": N(NO, "juniper", "dwarf_birch"),
                  "shrubs": N(NO, "juniper", "heather", "lingon")},
        "steppe": {"low": N(S, "elm") + N(F, "birch", "oak"), "mid": N(F, "birch", "pine") + N(S, "elm"),
                   "high": N(F, "pine"), "krumm": N(MT, "juniper"), "shrubs": N(S, "rosehip", "wormwood")},
    },
}
# the woods' trees and undergrowth come from FORESTS now: the old die-a-cell tree and bush rules go
for _g in ("forest", "grass"):
    SCATTER[_g] = [r for r in SCATTER[_g] if not r.get("shadow") and "raspberry" not in r["pick"][0]]


def EMB(*names):   # the rocks grown into a slope (made in embedded())
    return [f"na_{MT}_{n}_emb{v}" for n in names for v in range(2)]


CLUSTERS = [
    {"name": "talus", "grounds": GREEN + ["dirt", "rock", "sand"], "where": "foot", "every_m": 9, "chance": 0.7, "radius_m": 3.5, "count": [3, 7],
     "core": N(MT, "rock_pile", "boulder"), "rim": N(MT, "scree", "boulder") + ["up_rock1", "up_rock2", "up_pebbles1"], "shadow": True},
    {"name": "slope_scree", "grounds": ["rock", "dirt"], "where": "slope", "every_m": 11, "chance": 0.55, "radius_m": 4.0, "count": [3, 6],
     "face_south": True,
     "core": EMB("boulder", "rock_pile"), "rim": N(MT, "scree") + ["up_rock1", "up_rock2", "up_pebbles1", "up_pebbles2"]},
    {"name": "ledge_crags", "grounds": ["rock"], "where": "slope", "face_south": True, "every_m": 16, "chance": 0.45, "radius_m": 3.0, "count": [1, 3],
     "core": EMB("crag_small", "crag_big"), "rim": EMB("boulder") + N(MT, "scree")},
    {"name": "green_slope_rocks", "grounds": GREEN, "where": "slope", "face_south": True, "every_m": 14, "chance": 0.5, "radius_m": 3.0, "count": [1, 4],
     "core": EMB("boulder", "rock_pile"), "rim": ["up_rock1", "up_pebbles1"]},
    {"name": "summit_spires", "grounds": ["rock"], "where": "flat", "every_m": 22, "chance": 0.4, "radius_m": 3.0, "count": [1, 3],
     "core": N(MT, "spire", "crag_big"), "rim": N(MT, "boulder", "crag_small"), "shadow": True},
    {"name": "mountain_pines", "grounds": ["rock", "dirt"], "where": "flat", "every_m": 18, "chance": 0.4, "radius_m": 4.0, "count": [1, 4],
     "core": N(MT, "pine"), "rim": N(MT, "juniper", "snag", "edelweiss"), "shadow": True},
    {"name": "snow_rocks", "grounds": ["snow"], "where": "flat", "every_m": 20, "chance": 0.4, "radius_m": 3.5, "count": [1, 4],
     "core": N(MT, "crag_snow"), "rim": ["up_rock_snow"] + N(NO, "snowdrift"), "shadow": True},
    {"name": "snow_foot", "grounds": ["snow"], "where": "foot", "every_m": 12, "chance": 0.5, "radius_m": 3.0, "count": [2, 5],
     "core": N(NO, "snowdrift", "boulder"), "rim": ["up_rock_snow"] + N(NO, "ice")},
    {"name": "field_boulders", "grounds": GREEN, "where": "flat", "every_m": 34, "chance": 0.35, "radius_m": 2.5, "count": [1, 4],
     "core": N(F, "boulder"), "rim": ["up_rock1", "up_pebbles1", "up_pebbles2"],
     "sets": {"hellenic": {"core": N(M, "boulder"), "rim": ["up_rock1", "up_pebbles1"] + N(M, "thyme")},
              "nilotic": {"core": N(NI, "boulder", "mound"), "rim": ["up_pebbles1", "up_pebbles2"]},
              "mesopotamian": {"core": N(NI, "boulder", "mound"), "rim": ["up_pebbles1", "up_pebbles2"]},
              "norse": {"core": N(NO, "boulder", "moss_stones"), "rim": N(NO, "moss_stones", "lingon") + ["up_rock1"]},
              "steppe": {"core": N(S, "kurgan_stone"), "rim": ["up_rock1", "up_pebbles1"] + N(S, "feather_small")}}},
    {"name": "hidden_pebbles", "grounds": ["grass", "meadow"], "where": "flat", "every_m": 10, "chance": 0.5, "radius_m": 1.6, "count": [2, 5],
     "core": ["up_pebbles1", "up_pebbles2"], "rim": ["up_pebbles1", "up_pebbles2", "up_rock1"]},
]

# LR-185: stand-in rocks by where they lie (rock_parts.py) till codex draws raw4/rocks_*: each cluster's core takes
# the rock of its place, the drawn boulders stay in the rim for variety
import rock_parts  # noqa: E402
# codex's rocks (raw4/rocks_<place>.png, 12 a sheet; rocks_belts: a row a belt) take the stand-ins' names when drawn
CODEX_ROCKS = os.path.exists(os.path.join(HERE, "raw4", "rocks_flat.png"))
ROCK_N = 12 if CODEX_ROCKS else rock_parts.PER
RK = lambda place, n=ROCK_N: [f"rk_{place}_{i}" for i in range(n)]
EMB_RK = lambda place: [f"rk_{place}_{i}_emb{v}" for i in range(ROCK_N) for v in range(2)]
ROCK_W = {"flat": 44, "foot": 38, "slope": 46, "cliff": 36, "snow": 42, "belts": 44}   # the median width, art px
BELT_ROW = {"hellenic": 0, "nilotic": 1, "mesopotamian": 1, "forest": 2, "norse": 2}   # steppe: the flat sheet's first row


def codex_rocks():
    """-> [(name, image)] the same names as rock_parts.all_rocks, cut from codex's sheets"""
    out, sheets = [], {}
    for place in rock_parts.PLACES + ["belts"]:
        cells = grid_things(os.path.join(HERE, "raw4", f"rocks_{place}.png"), [f"c{k}" for k in range(12)])
        ws = sorted(im.width for _, im in cells)
        k = ROCK_W[place] / (ws[len(ws) // 2] if ws else 300)
        sheets[place] = [(n, quant(im.resize((max(2, round(im.width * k)), max(2, round(im.height * k))), Image.Resampling.BOX), 28)) for n, im in cells]
    for place in rock_parts.PLACES:
        out += [(f"rk_{place}_{i}", im) for i, (_, im) in enumerate(sheets[place][:ROCK_N])]
    for b in rock_parts.BELTS:
        row = [im for n, im in sheets["belts"] if int(n[1:]) // 4 == BELT_ROW[b]] if b in BELT_ROW else [im for _, im in sheets["flat"][:4]]
        out += [(f"rk_flat_{b}_{i}", im) for i, im in enumerate(row[:4])]
        out += [(f"rk_foot_{b}_{i}", im) for i, im in enumerate(row[:2])]
    return out


if True:
    for _c in CLUSTERS:
        nm = _c["name"]
        if nm == "talus":
            _c["rim"] = _c["core"] + _c["rim"]
            _c["core"] = RK("foot")
            _c["sets"] = {b: {"core": [f"rk_foot_{b}_{i}" for i in range(2)] + RK("foot", 2), "rim": _c["rim"]} for b in rock_parts.BELTS}
        elif nm in ("slope_scree", "green_slope_rocks"):
            _c["rim"] = _c["core"][:2] + _c["rim"]
            _c["core"] = EMB_RK("slope")
        elif nm == "ledge_crags":
            _c["rim"] = _c["core"][:2] + _c["rim"]
            _c["core"] = EMB_RK("cliff")
        elif nm == "snow_rocks":
            _c["core"] = RK("snow") + _c["core"]
        elif nm == "field_boulders":
            _c["rim"] = _c["core"] + _c["rim"]
            _c["core"] = RK("flat")
            for b, e in _c.get("sets", {}).items():
                e["rim"] = e["core"] + e["rim"]
                e["core"] = [f"rk_flat_{b}_{i}" for i in range(rock_parts.PER)]
    EMBED_RK = {f"rk_{p}_{i}" for p in ("slope", "cliff") for i in range(ROCK_N)}

# LR-184: the thick grass. Tufts are drawn here in tones of white (dark at the foot, light at the
# tips) and coloured in the window by the ground's own tones, so one set serves every land.
# LR-185: the kinds codex drew (raw4/parts_<sheet>.png, a 4 x 3 grid; cells counted left to right, row by row):
# which cells are trunks, boughs, clumps (the first clump is the crown's main mass). The parts keep codex's
# proportions; the whole kind is scaled so its trunks (or "ref": its clumps) are h art px tall (median); <part>_k scales one part more.
CODEX_KITS = {
    "birch": {"sheet": "birch", "trunks": [0, 1, 2, 3], "boughs": [4, 5, 6, 7], "clumps": [8, 9, 10, 11], "h": 150},
    "olive": {"sheet": "olive", "trunks": [0, 1, 2, 3], "boughs": [4, 5, 6, 7], "clumps": [8, 9, 10, 11], "h": 150},
    "linden": {"sheet": "linden_fruit", "trunks": [0, 1, 2, 3], "boughs": [4, 5, 6, 7], "clumps": [8, 9, 11], "h": 110},
    "fruit": {"sheet": "linden_fruit", "trunks": [0, 1, 2], "boughs": [4, 5, 6, 7], "clumps": [10, 8], "h": 92},
    "spruce": {"sheet": "spruce", "trunks": [0, 1], "clumps": [4, 5, 6, 7, 8, 9, 10, 11], "h": 236},
    "pine": {"sheet": "pine", "trunks": [0, 1, 3], "boughs": [4, 5, 6, 7], "clumps": [8, 9, 10, 11], "h": 184},
    # the cypress: codex's whole columns (trees_cypress_palm row 1) on a short trunk; the palm: a trunk of the parts sheet
    # under the crown cut from codex's whole palms (the top clumps_crop of each picture); clumps_h — the clumps' own height
    "cypress": {"sheet": "cypress_palm", "trunks": [3], "h": 22, "trunks_w": 0.7, "clumps_from": "trees_cypress_palm", "clumps": [0, 1, 2],
                "clumps_h": 190},
    "palm": {"sheet": "cypress_palm", "trunks": [4, 5, 6], "h": 210, "trunks_w": 0.55, "form": "crown_high",
             "clumps_from": "trees_cypress_palm", "clumps": [4, 5, 6, 7], "clumps_crop": 0.42, "clumps_h": 96},
    "acacia": {"sheet": "acacia_dead", "trunks": [8, 9], "h": 120, "form": "crown_high", "clumps": [4, 5, 6, 7], "clumps_k": 1.25},
    "bush": {"sheet": "bush", "trunks": [], "clumps": [4, 5, 6, 7], "h": 62, "ref": "clumps"},
    "acacia_dead": {"sheet": "acacia_dead", "trunks": [0, 1, 2, 3, 8, 9], "boughs": [11], "clumps": [], "h": 110},
}


def codex_kit(kind, lay, items):
    """a kit from a codex sheet by CODEX_KITS: the parts sliced by the grid, scaled together, named kit_<kind>_<part><i>"""
    form, _, size, sway = kit_parts.kit(kind if kind in kit_parts.KINDS else "pine", 4000 + (kit_parts.KINDS.index(kind) if kind in kit_parts.KINDS else 99))
    form = lay.get("form", form)
    cut = lambda sheet: dict(grid_things(os.path.join(HERE, "raw4", f"{sheet}.png"), [f"c{k}" for k in range(12)]))
    cells = cut(f"parts_{lay['sheet']}")
    ref = [cells[f"c{i}"].height for i in lay[lay.get("ref", "trunks")] if f"c{i}" in cells]
    k = lay["h"] / (sorted(ref)[len(ref) // 2] if ref else 300)
    ent = {"form": form, "trunks": [], "boughs": [], "clumps": [], "size": size, "sway_m": sway}
    for part in ("trunks", "boughs", "clumps"):
        src, kpart = cells, k
        if lay.get(part + "_from"):   # the part from another sheet, cropped, scaled to its own height
            src = cut(lay[part + "_from"])
            if lay.get(part + "_crop"):
                src = {n: im.crop((0, 0, im.width, max(2, round(im.height * lay[part + "_crop"])))) for n, im in src.items()}
            hs = sorted(src[f"c{i}"].height for i in lay[part] if f"c{i}" in src)
            kpart = lay.get(part + "_h", 100) / (hs[len(hs) // 2] if hs else 300)
        for j, i in enumerate(lay.get(part, [])):
            im = src.get(f"c{i}")
            if im is None:
                continue
            kp = kpart * lay.get(part + "_k", 1.0)   # a part drawn too big beside the others
            a = np.array(im)   # the magenta's fringe left round thin leaves: off
            fr = (a[..., 0].astype(int) - a[..., 1] > 60) & (a[..., 2].astype(int) - a[..., 1] > 60)
            a[fr, 3] = 0
            im = Image.fromarray(a, "RGBA")
            kw = kp * lay.get(part + "_w", 1.0)   # and narrower (the cypress's column)
            im = quant(im.resize((max(2, round(im.width * kw)), max(2, round(im.height * kp))), Image.Resampling.BOX), 28)
            full = f"kit_{kind}_{part[:-1]}{j}"
            items.append((full, im))
            if part == "boughs":
                al = np.array(im)[..., 3] > 0
                ent["boughs"].append({"name": full, "thick": "right" if al[:, al.shape[1] // 2:].sum() > al[:, : al.shape[1] // 2].sum() else "left"})
            else:
                ent[part].append(full)
                if part == "trunks":
                    ent.setdefault("trunk_top", []).append(round(kit_parts.top_dx(im), 1))
    return ent


# LR-185: the trees and bushes in the grass's wind: bend — how far the top goes in a full gust, a share of the height;
# sway — the slow sway of its own (sway_hz); flutter_m — the leaves' own flutter at the top (flutter_hz);
# still — the pictures that do not move (by a part of the name)
TREE_WIND = {"bend": 0.02, "sway": 0.006, "sway_hz": 0.28, "flutter_m": 0.014, "flutter_hz": 1.1,
             "still": ["boulder", "rock", "rk_", "stone", "crag", "spire", "scree", "pile", "stump", "log", "skull", "mound",
                       "ice", "snowdrift", "crystal", "baba", "kurgan", "pebble", "emb", "snag", "tumbleweed"]}

GRASS_VARIANTS = 12
FLOWER_VARIANTS = 6
GRASS = {
    "per_m2": 10, "px_per_m": 16, "min_px_per_m": 12, "thin_below_px_per_m": 20,
    "sprites": [f"gr_{k}" for k in range(GRASS_VARIANTS)], "flowers": [f"gf_{k}" for k in range(FLOWER_VARIANTS)],
    "tone_patch_m": 6.0,
    "wind": {"sway_m": 0.05, "sway_hz": 0.45, "gust_m": 0.2, "gust_speed_m": 3.0, "gust_scale_m": 7.0, "dir": [1.0, 0.35]},
    "bend": {"radius_m": 0.75, "push_m": 0.28, "squash": 0.55},
    "mouse": {"radius_m": 1.9, "push_m": 0.95, "squash": 0.92, "ease_s": 0.12},
    "grounds": {
        "grass": {"k": 1.0, "flowers": 0.012, "colours": ["#3f7d2e", "#519334", "#66a83c", "#7fbc48", "#98c654"]},
        "meadow": {"k": 1.2, "flowers": 0.06, "colours": ["#529034", "#6aa63c", "#86ba48", "#a8cc58", "#c2d066"]},
        "forest": {"k": 0.45, "flowers": 0.004, "colours": ["#275626", "#346c2c", "#438234", "#55963c"]},
        "marsh": {"k": 0.8, "flowers": 0.0, "colours": ["#3c5e32", "#50723a", "#688644", "#829a50"]},
    },
    "sets": {"steppe": {"grass": {"k": 1.1, "flowers": 0.02, "colours": ["#7a963e", "#96aa4a", "#b4b85a", "#d0c670", "#e0d088"]},
                        "meadow": {"k": 1.25, "flowers": 0.05, "colours": ["#96aa4a", "#b4b85a", "#d0c670", "#e2d48c"]}},
             "nilotic": {"grass": {"k": 0.8, "flowers": 0.008, "colours": ["#588a34", "#6e9e3c", "#8ab048", "#a8c058"]}},
             "mesopotamian": {"grass": {"k": 0.7, "flowers": 0.008, "colours": ["#688c38", "#84a044", "#a0b052", "#bcbc62"]}},
             "hellenic": {"grass": {"k": 0.95, "flowers": 0.02, "colours": ["#467f30", "#5c9636", "#78aa40", "#96bc50", "#b4c463"]}},
             "norse": {"grass": {"k": 0.9, "flowers": 0.006, "colours": ["#3a6e34", "#4a8238", "#5c9644", "#74a852"]}}},
}


def _blades(rnd, W, H, n, lo, hi, spread, tall=1.0):
    """blades as (length, foot x, lean, tone), the long ones first"""
    out = []
    for i in range(n):
        x0 = (W - 1) / 2 + rnd.uniform(-spread, spread)
        ln = min(H - 1, rnd.uniform(lo, hi) * tall)
        lean = (x0 - (W - 1) / 2) * rnd.uniform(0.25, 0.8) + rnd.uniform(-1.5, 1.5)
        out.append((ln, x0, lean, rnd.choice([0.84, 0.92, 1.0])))
    return sorted(out, reverse=True)


EMBED = set(N(MT, "boulder", "rock_pile", "crag_small", "crag_big"))


def embedded(im, seed):
    """a rock that grows out of a slope falling toward the viewer: its foot is sunk (the lower part breaks up into
    the ground with a ragged edge, no flat base) and a streak of scree runs down from it"""
    import random
    rnd = random.Random(seed)
    if rnd.random() < 0.5:
        im = im.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
    a = np.array(im.convert("RGBA"))
    H, W = a.shape[:2]
    cut = int(H * rnd.uniform(0.58, 0.7))            # below this the rock goes into the ground
    edge = np.zeros(W)
    v = 0.0
    for x in range(W):                               # a ragged line, lower at the sides (the slope wraps the rock)
        v = v * 0.7 + rnd.uniform(-1.6, 1.6)
        edge[x] = cut + v + 0.12 * H * (abs(x - W / 2) / (W / 2)) ** 2 * rnd.choice([1, 1, -0.3])
    out = np.zeros((cut + int(H * 0.45), W, 4), dtype=np.uint8)
    for x in range(W):
        e = int(edge[x])
        col = a[: min(H, max(0, e)), x]
        out[: len(col), x] = col
        if 2 < e <= H and col.shape[0] and col[-1, 3]:   # the buried edge lies in shade
            for d in (1, 2):
                if e - d >= 0 and out[e - d, x, 3]:
                    out[e - d, x, :3] = (out[e - d, x, :3] * (0.62 if d == 1 else 0.8)).astype(np.uint8)
    solid = a[a[..., 3] > 0][:, :3]
    tones = [tuple(int(c) for c in np.percentile(solid, q, axis=0)) for q in (20, 50, 80)]
    for _ in range(int(W * 0.5)):                    # scree below, thinning downward
        x = int(rnd.gauss(W / 2, W / 4.5))
        t = rnd.random() ** 1.6
        y = int(cut + 2 + t * H * 0.4)
        if 0 <= x < W - 1 and y < out.shape[0] - 1 and not out[y, x, 3]:
            out[y, x] = tones[rnd.choice([1, 2])] + (255,)
            if rnd.random() < 0.5:
                out[y, x + 1] = tones[1] + (255,)
            out[y + 1, x] = tones[0] + (255,)
    t = Image.fromarray(out, "RGBA")
    return t.crop(t.getbbox())


KITS = ["oak"]
# LR-185: the kinds whose parts are drawn by code for now (kit_parts.py) till codex draws them (raw4/parts_<kind>.png)
import kit_parts  # noqa: E402
KITS += [k for k in kit_parts.KINDS if k not in KITS]
# LR-185: cypresses and palms read badly assembled from parts: codex drew them whole (raw4/trees_cypress_palm.png,
# a 4 x 3 grid); each picture named here takes the place of the old one in every list, with its height in metres
WHOLE_SHEET = os.path.join(HERE, "raw4", "trees_cypress_palm.png")
WHOLE = {"na_mediterranean_cypress": [(0, 6.5), (1, 6.0), (2, 4.5), (3, 2.6)],
         "na_nile_date_palm": [(4, 8.0), (5, 6.5), (6, 7.0), (7, 3.2), (10, 3.0)],
         "na_nile_doum_palm": [(8, 7.0), (9, 7.0), (11, 2.2)]}
WHOLE = {}   # LR-185: off: the whole pictures did not move with the wind; the sheet feeds the cypress and palm kits instead
KITS += ["acacia"]


def whole_trees():
    """-> [(name, image)], {old name: [new names]}: the whole trees cut from the sheet"""
    if not os.path.exists(WHOLE_SHEET):
        return [], {}
    cells = dict(grid_things(WHOLE_SHEET, [f"c{k}" for k in range(12)]))
    out, expand = [], {}
    for old, picks in WHOLE.items():
        for j, (i, hm) in enumerate(picks):
            im = cells.get(f"c{i}")
            if im is None:
                continue
            a = np.array(im)
            a[(a[..., 0].astype(int) - a[..., 1] > 60) & (a[..., 2].astype(int) - a[..., 1] > 60), 3] = 0
            im = Image.fromarray(a, "RGBA")
            h = max(4, round(hm * PX))
            nm = f"{old}_w{j}"
            out.append((nm, quant(im.resize((max(2, round(im.width * h / im.height)), h), Image.Resampling.BOX), 28)))
            expand.setdefault(old, []).append(nm)
    return out, expand
# the whole picture a kit takes the place of in the scatter and the sim's things
KIT_SWAP = {"oak": [f"na_forest_oak"], "birch": ["na_forest_birch"], "olive": ["na_mediterranean_olive_old", "na_mediterranean_olive_young"],
            "linden": ["na_forest_linden"], "fruit": ["na_forest_rowan", "na_mediterranean_fig"], "spruce": ["na_forest_spruce"],
            "pine": ["na_forest_pine"], "cypress": ["na_mediterranean_cypress"], "palm": ["na_nile_date_palm"],
            "bush": ["na_forest_hazel"], "acacia_dead": ["na_steppe_dead_tree"]}
# LR-185 (03.12, «убери не наши динамичные деревья»): no whole tree pictures any more, every tree is a kit (it bends
# and flutters in the wind); the old pictures go to the nearest kit
KIT_SWAP["cypress"] = ["na_mediterranean_cypress"]
KIT_SWAP["palm"] = ["na_nile_date_palm", "na_nile_doum_palm"]
KIT_SWAP["pine"] += ["na_mediterranean_stone_pine", "na_mountain_pine", "na_north_pine_gnarled"]
KIT_SWAP["spruce"] += ["na_north_spruce_snow"]
KIT_SWAP["bush"] += ["na_mediterranean_laurel", "na_mountain_juniper", "na_north_juniper", "na_north_dwarf_birch", "na_nile_tamarisk"]
KIT_SWAP["linden"] += ["na_nile_sycomore"]
KIT_SWAP["oak"] += ["na_steppe_elm"]
KIT_SWAP["acacia_dead"] += ["na_mountain_snag"]
KIT_SWAP["acacia"] = ["na_nile_acacia"]
KIT_SCALE = 0.30   # raw px -> art px (a trunk about 2.2 m)


def tuft(k):
    """a thick tuft, 16 x 15 px at 16 px a metre: many 1 px blades fanning from a dense dark foot, lighter
    upward, in tones of white (the window colours it). Every fourth is tall with seed heads, every fourth low and wide."""
    import random
    rnd = random.Random(1850 + k)
    W, H = 16, 15
    a = np.zeros((H, W, 4), dtype=np.uint8)
    kind = k % 4   # 0, 1 plain; 2 low and wide; 3 tall with heads
    blades = _blades(rnd, W, H, rnd.randint(9, 12), 5.0 if kind != 2 else 3.5, 9.0 if kind != 2 else 6.0, 4.6 if kind != 2 else 6.0, 1.45 if kind == 3 else 1.0)
    for ln, x0, lean, tone in blades:
        for y in range(int(round(ln)) + 1):
            t = y / max(1.0, ln)
            x = int(round(x0 + lean * t * t))
            if not (0 <= x < W):
                continue
            v = [0.42, 0.55, 0.7, 0.85, 1.0][min(4, int(t * 4.6))] * tone
            a[H - 1 - y, x] = (int(255 * v),) * 3 + (255,)
        if kind == 3 and rnd.random() < 0.6:   # a seed head: two light pixels at the tip
            x = int(round(x0 + lean)); y = H - 1 - int(round(ln))
            for dx, dy in ((0, 0), (0, -1), (1 if lean >= 0 else -1, 0)):
                if 0 <= x + dx < W and 0 <= y + dy < H:
                    a[y + dy, x + dx] = (255, 255, 255, 255)
    for x in range(W):   # the foot is one dark mass
        if a[H - 1, x, 3] or (0 < x < W - 1 and a[H - 1, x - 1, 3] and a[H - 1, x + 1, 3]):
            a[H - 1, x] = (100, 100, 100, 255)
    return Image.fromarray(a, "RGBA")


FLOWERS = [("#f2d14a", "#fff3a8"), ("#f4f0e6", "#ffffff"), ("#d8483c", "#f28a6a"), ("#8a6ad0", "#c0a8f0"), ("#e88ab8", "#fbc8dc"), ("#5a8ae0", "#a8c8f8")]


def flower(k):
    """a flowering tuft in its own colours (not tinted): green stems, two to four heads"""
    import random
    rnd = random.Random(1870 + k)
    W, H = 12, 13
    a = np.zeros((H, W, 4), dtype=np.uint8)
    pet, lit = [tuple(int(c[i:i + 2], 16) for i in (1, 3, 5)) for c in FLOWERS[k % len(FLOWERS)]]
    for ln, x0, lean, tone in _blades(rnd, W, H, rnd.randint(4, 6), 4.0, 9.0, 3.5):
        for y in range(int(round(ln)) + 1):
            t = y / max(1.0, ln)
            x = int(round(x0 + lean * t * t))
            if 0 <= x < W:
                g = [(47, 100, 40), (63, 125, 46), (81, 147, 52)][min(2, int(t * 3))]
                a[H - 1 - y, x] = g + (255,)
        if rnd.random() < 0.75:
            x = int(round(x0 + lean)); y = H - 1 - int(round(ln))
            for dx, dy, c in ((0, 0, lit), (1, 0, pet), (-1, 0, pet), (0, -1, pet), (0, 1, pet)):
                if 0 <= x + dx < W and 0 <= y + dy < H:
                    a[y + dy, x + dx] = c + (255,)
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
    items += codex_rocks() if CODEX_ROCKS else rock_parts.all_rocks()   # LR-185: the rocks by where they lie
    for name, im in list(items):   # LR-185: the same rocks grown into a slope
        if name in EMBED or name in EMBED_RK:
            for v in range(2):
                items.append((f"{name}_emb{v}", embedded(im, zlib.crc32(name.encode()) % 1000 + v)))
    kits = {}
    for kind in KITS:   # LR-185: the parts of the trees assembled in the window
        pth = os.path.join(HERE, "raw4", f"parts_{kind}.png")
        lay = CODEX_KITS.get(kind)
        if lay and os.path.exists(os.path.join(HERE, "raw4", f"parts_{lay['sheet']}.png")):
            ent = codex_kit(kind, lay, items)
        elif os.path.exists(pth):
            pn = [f"trunk{k}" for k in range(4)] + [f"bough{k}" for k in range(4)] + [f"clump{k}" for k in range(4)]
            ent = {"form": "round", "trunks": [], "boughs": [], "clumps": [], "size": [0.8, 1.15], "sway_m": 0.06}
            for name, im in grid_things(pth, pn):
                part = quant(im.resize((max(2, round(im.width * KIT_SCALE)), max(2, round(im.height * KIT_SCALE))), Image.Resampling.BOX), 28)
                full = f"kit_{kind}_{name}"
                items.append((full, part))
                if name.startswith("bough"):
                    al = np.array(part)[..., 3] > 0
                    ent["boughs"].append({"name": full, "thick": "right" if al[:, al.shape[1] // 2:].sum() > al[:, : al.shape[1] // 2].sum() else "left"})
                else:
                    ent["trunks" if name.startswith("trunk") else "clumps"].append(full)
        else:
            form, parts, size, sway = kit_parts.kit(kind, 4000 + kit_parts.KINDS.index(kind))
            ent = {"form": form, "trunks": [], "boughs": [], "clumps": [], "size": size, "sway_m": sway, "stand_in": True}
            for part_kind in ("trunks", "clumps"):
                for i, im in enumerate(parts[part_kind]):
                    full = f"kit_{kind}_{part_kind[:-1]}{i}"
                    items.append((full, quant(im, 28)))
                    ent[part_kind].append(full)
            ent["trunk_top"] = [round(kit_parts.top_dx(im), 1) for im in parts["trunks"]]
            for i, (im, right) in enumerate(parts["boughs"]):
                full = f"kit_{kind}_bough{i}"
                items.append((full, quant(im, 28)))
                ent["boughs"].append({"name": full, "thick": "right" if right else "left"})
        kits[kind] = ent
    for k in range(GRASS_VARIANTS):
        items.append((f"gr_{k}", tuft(k)))
    for k in range(FLOWER_VARIANTS):
        items.append((f"gf_{k}", flower(k)))
    wt, expand = whole_trees()
    items += wt
    im, rects = atlas(items, 2048)
    im.save(os.path.join(SPR, "nature_art.png"))
    swap = {n: f"kit:{k}" for k, names in KIT_SWAP.items() if k in kits for n in names}

    def sw(lst):
        lst[:] = [m for n in lst for m in (expand.get(n) or [swap.get(n, n)])]
    for rules in SCATTER.values():
        for r in rules:
            sw(r["pick"])
            for l in r.get("sets", {}).values():
                sw(l)
    for l in TALL.values():
        sw(l)
    for r in CLUSTERS:   # the clusters' trees too (a krummholz ledge, a grove's rim)
        sw(r["core"]), sw(r["rim"])
        for e in r.get("sets", {}).values():
            sw(e["core"]), sw(e["rim"])
    for e in FORESTS["sets"].values():   # a grove leads with a kind by its place in the list: one entry a kind here
        for l in e.values():
            l[:] = [expand[n][0] if n in expand else n for n in l]
            sw(l)
            for n in l:
                assert n in rects or n.startswith("kit:"), n
    for m in TALL_SETS.values():
        for l in m.values():
            sw(l)
    names = set(rects)
    for r in CLUSTERS:
        for n in r["core"] + r["rim"]:
            assert n in names or n.startswith(("up_", "kit:")), n
    for g, rules in SCATTER.items():
        for r in rules:
            for lst in [r["pick"]] + list(r.get("sets", {}).values()):
                for n in lst:
                    assert n in names or n.startswith(("up_", "kit:")), n
    doc = ("LR-184: природа пиксель-артом по поясам сеттинга (исходники нарисованы через codex, tools/content_gen/vibe_art/raw3; сборка pack_nature.py, правьте там)."
           " sprites: картинки в nature_art.png, px_per_m пикселей на метр, вещь стоит на середине нижней строки."
           " scatter_ground заменяет россыпь nature2d.json по землям: у правила pick — что растёт везде, sets — что растёт в поясе"
           " (набор ближайшего поселения, как у построек: build_mats.json style_sets); остальные поля как в nature2d.json."
           " tall / tall_sets: какими картинками стоят объекты сима по типу (и по набору). Имена up_* — прежние спрайты nature2d.json."
           " grass: густая трава: per_m2 пучков на квадратный метр (умножается на k земли), sprites — пучки gr_* в тонах белого, красятся цветами земли"
           " (grounds: земля сима -> k и colours; sets: то же по набору пояса); ниже min_px_per_m пикселей на метр трава не рисуется;"
           " wind: качание (sway_m, sway_hz) и порывы, бегущие по полю (gust_m, gust_speed_m, gust_scale_m, dir);"
           " bend: под ногами в радиусе radius_m трава отклоняется на push_m и приседает на долю squash;"
           " mouse: то же под курсором (трава расступается, видно, что под ней), ease_s — за сколько секунд догоняет курсор."
           " flowers: цветущие пучки gf_* в своих цветах, доля у земли — flowers; tone_patch_m — размер пятен тона;"
           " ниже thin_below_px_per_m рисуется каждый второй пучок."
           " kits (LR-185): деревья из частей: form — как собирать (round крона шапками, crown_high крона наверху высокого ствола, tier ярусы хвои снизу вверх,"
           " column колонна кипариса, palm вайи от макушки, bush куст без ствола, bare голые сучья), stand_in — части временные (kit_parts.py), пока codex не нарисует свои; trunk_top — где верх ствола от середины картинки (px); trunks — стволы, boughs — сучья (у пальмы вайи) (thick — с какой стороны толстый конец), clumps — шапки листвы (первая — главная масса кроны),"
           " size — разброс роста, sway_m — качание кроны; в pick, tall дерево набора пишется как kit:<имя>, окно собирает каждое дерево по его зерну."
           " clusters: кучки по месту: grounds — покрашенные земли, where — flat (ровное место), foot (подножие склона или обрыва), slope (склон), cliff (отвес), any;"
           " every_m — шаг решётки центров, chance — доля клеток решётки с кучкой, count — от и до штук в радиусе radius_m, core — что в середине, rim — что по краю,"
           " face_south — только склоны, падающие к зрителю; sets — свои core и rim у набора пояса."
           " forests (LR-185): леса по картам плотности, см. FORESTS в pack_nature.py: плотность = земля (grounds) x поляны (шум рощ, clear_lo..clear_hi), дерево на решётке step_m, если хэш ниже плотности, склон не круче slope_max и земля в edge_m ровная; bands — доли высоты снега (low, mid, high, krumm); у рощи grove_m главная порода (lead) и вторая (second); shrubs — кусты, гуще всего на опушке; critters — лесные звери animals2d.json: дом в клетке step_m на лесной земле (плотность земли от min_density, поляны тоже), бродят в range_m вокруг, sets — виды по поясу (повтор = чаще)."
           " tree_wind (LR-185): деревья и кусты на ветру травы: bend — насколько верх уходит в полный порыв (доля высоты), sway/sway_hz — своё медленное качание, flutter_m/flutter_hz — дрожь листвы у верха, still — что не шевелится (часть имени)."
           " LR-185: россыпь идёт по покрашенной земле рельефа (скала rock, снег snow — как в terrain_paint.json), у правил slope_max.")
    with open(os.path.join(SPR, "nature_art.json"), "w", encoding="utf-8") as f:
        json.dump({"_doc": doc, "image": "nature_art.png", "normal_light": 0.8, "px_per_m": PX, "scatter_ground": SCATTER, "tall": TALL, "tall_sets": TALL_SETS, "clusters": CLUSTERS, "forests": FORESTS, "tree_wind": TREE_WIND, "kits": kits, "grass": GRASS, "sprites": rects},
                  f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("nature_art", im.size, len(rects))


if __name__ == "__main__":
    main()
