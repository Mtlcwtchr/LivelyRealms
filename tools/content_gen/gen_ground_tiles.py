"""LR-185: the paved grounds drawn as textures (content/sprites_2d/ground_tiles.png + terrain_paint.json "tile_images").
codex drew the sheets (tools/content_gen/vibe_art/raw5/ground_<name>.png); each is made tileable (a cross-fade
of its edges), brought down to period_m metres at 16 px a metre and to a small palette. The painter of the 3D
terrain lays a paved tile (terrain_paint.json edges.onto) from its texture by world position, so the picture runs
across the cells instead of repeating every metre; the wear (moss, soil, cracks) follows its own joints.
Run: python tools/content_gen/gen_ground_tiles.py
"""
import json
import os

import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SPR = os.path.join(ROOT, "content", "sprites_2d")
RAW = os.path.join(ROOT, "tools", "content_gen", "vibe_art", "raw5")
PPM = 16
# tile sprite -> (codex sheet, metres the sheet covers)
TILES = {"tl_road": ("road", 6), "tl_field": ("field", 6)}


def tileable(a, k):
    """a cross-fade of k px at each edge with the opposite one, both ways"""
    a = a.astype(float)
    n = a.shape[0]
    for ax in (0, 1):
        a = np.moveaxis(a, ax, 0)
        for i in range(k):
            w = 0.5 * (1 - (i + 0.5) / k)   # at the very edge half and half
            lo, hi = a[i].copy(), a[n - 1 - i].copy()
            a[i] = lo * (1 - w) + hi * w
            a[n - 1 - i] = hi * (1 - w) + lo * w
        a = np.moveaxis(a, 0, ax)
    return a


def main():
    tiles, ims = {}, []
    x = 0
    for name, (sheet, period) in TILES.items():
        p = os.path.join(RAW, f"ground_{sheet}.png")
        if not os.path.exists(p):
            continue
        n = period * PPM
        im = Image.open(p).convert("RGB")
        s = min(im.size)
        im = im.crop((0, 0, s, s)).resize((n * 2, n * 2), Image.Resampling.BOX)
        a = tileable(np.array(im), n // 6)
        im = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGB").resize((n, n), Image.Resampling.BOX)
        im = im.quantize(colors=24, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert("RGB")
        ims.append((x, im))
        tiles[name] = {"x": x, "y": 0, "w": n, "period_m": period}
        x += n
    out = Image.new("RGB", (max(1, x), max(im.height for _, im in ims) if ims else 1))
    for x0, im in ims:
        out.paste(im, (x0, 0))
    out.save(os.path.join(SPR, "ground_tiles.png"))
    p = os.path.join(SPR, "terrain_paint.json")
    d = json.load(open(p, encoding="utf-8"))
    d["tile_images"] = {"_doc": "LR-185: мощёные земли текстурой: tiles — спрайт тайла -> кусок image (x, y, w — квадрат), period_m — сколько метров он покрывает;"
                                " покраска 3D-рельефа кладёт его по мировым координатам (земли из edges.onto), износ идёт по его швам."
                                " Делает tools/content_gen/gen_ground_tiles.py из листов codex vibe_art/raw5.",
                        "image": "ground_tiles.png", "tiles": tiles}
    if "tl_field" in tiles and "field" not in d["edges"]["onto"]:   # the fields painted too: the turf overhangs them
        d["edges"]["onto"].append("field")
    with open(p, "w", encoding="utf-8") as f:
        json.dump(d, f, ensure_ascii=False, indent=1)
        f.write("\n")
    print("ground_tiles", out.size, tiles)


if __name__ == "__main__":
    main()
