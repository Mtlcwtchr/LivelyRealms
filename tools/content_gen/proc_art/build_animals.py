"""LR-246: render procedural animal sheets (layout of animals2d.json). python build_animals.py out_dir [names...]"""
import json
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from animals import render  # noqa: E402
from build import resolve  # noqa: E402
from pa import seed_of  # noqa: E402


def main(out_dir, names=None):
    pals = json.load(open(os.path.join(HERE, "recipes", "palettes.json"), encoding="utf-8"))
    rec = json.load(open(os.path.join(HERE, "recipes", "animals.json"), encoding="utf-8"))["animals"]
    os.makedirs(out_dir, exist_ok=True)
    for n, p in rec.items():
        if names and n not in names:
            continue
        p = resolve(p, pals)
        img = render(p, pals, p["frame"], p["foot"], seed_of("animal", n))
        Image.fromarray(img, "RGBA").save(os.path.join(out_dir, n + ".png"))


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2:] or None)
