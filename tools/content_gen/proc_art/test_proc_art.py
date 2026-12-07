"""LR-246 checks (no screenshots): determinism, tiling seams, palette size, alpha of props.
  python test_proc_art.py
"""
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from build import render  # noqa: E402


def main():
    pals = json.load(open(os.path.join(HERE, "recipes", "palettes.json"), encoding="utf-8"))
    rec = json.load(open(os.path.join(HERE, "recipes", "pilot.json"), encoding="utf-8"))
    bad = 0
    for a in rec["assets"]:
        x = render(a, pals); y = render(a, pals)
        if not np.array_equal(x, y):
            print("NONDETERMINISTIC", a["name"]); bad += 1
        colors = len(np.unique(x[x[..., 3] > 0][:, :3], axis=0))
        if colors > 40:
            print("TOO MANY COLORS", a["name"], colors); bad += 1
        if "size" in a and a["kind"] not in ("plaster",):  # tileable materials: wrap seam no worse than interior
            f = x[..., :3].astype(int)
            seam = np.abs(f[:, 0] - f[:, -1]).mean()
            inner = np.abs(f[:, 1:] - f[:, :-1]).mean()
            if seam > inner * 2.5 + 8:
                print("SEAM", a["name"], round(seam, 1), round(inner, 1)); bad += 1
        if "size" not in a and (x[0].max() > 0 and x[0, :, 3].any()):
            print("PROP TOUCHES TOP EDGE", a["name"]); bad += 1
    print("proc_art:", "OK" if not bad else f"{bad} problems", len(rec["assets"]), "assets")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
