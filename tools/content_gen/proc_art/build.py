"""LR-246: render a recipe file to PNGs. Deterministic: same recipe -> byte-identical output.

  python build.py recipes/pilot.json out/pilot
"""
import json
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from materials import MATERIALS  # noqa: E402
from pa import seed_of  # noqa: E402
from props import PROPS  # noqa: E402


def resolve(obj, pals):
    if isinstance(obj, dict):
        return {k: (pals[v] if k.endswith("ramp") and isinstance(v, str) else resolve(v, pals)) for k, v in obj.items()}
    if isinstance(obj, list):
        return [resolve(v, pals) for v in obj]
    return obj


def render(asset, pals):
    a = resolve(asset, pals)
    seed = seed_of(a["name"], a.get("seed", 0))
    if a["kind"] in MATERIALS:
        W, H = a.get("size", [64, 64])
        return MATERIALS[a["kind"]](a, W, H, seed)
    return PROPS[a["kind"]](a, seed)


def main(recipe, out_dir):
    pals = json.load(open(os.path.join(HERE, "recipes", "palettes.json"), encoding="utf-8"))
    rec = json.load(open(recipe, encoding="utf-8"))
    os.makedirs(out_dir, exist_ok=True)
    for asset in rec["assets"]:
        img = render(asset, pals)
        Image.fromarray(img, "RGBA").save(os.path.join(out_dir, asset["name"] + ".png"))
    return rec


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
