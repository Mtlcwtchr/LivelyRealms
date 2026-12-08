"""LR-251: approval sheet of the culture pawns: each pawn in S, E, N (frame 0), labelled, scaled up.

  python pawn_sheet.py gbuf_dir out.png id:label [id:label ...]
"""
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

import faces as F

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "proc_art"))
from pilot_sheet import font  # noqa: E402

g, dst, items = sys.argv[1], sys.argv[2], [a.split(":", 1) for a in sys.argv[3:]]
DIRS, SC, COLS = "SEN", 3, 4
tiles = []
for pid, label in items:
    col = F.sheet(g, pid, DIRS, 1)                    # directions stacked vertically, one frame each
    n = col.shape[1]
    a, b, top = n // 4, 3 * n // 4, n // 8                   # the pawn fills the middle of its 2 m frame
    t = Image.fromarray(np.hstack([col[i * n + top:(i + 1) * n, a:b] for i in range(len(DIRS))]), "RGBA")
    tiles.append((label, t))
fw, fh = tiles[0][1].width * SC, tiles[0][1].height * SC
rows = (len(tiles) + COLS - 1) // COLS
out = Image.new("RGB", (COLS * (fw + 20) + 20, rows * (fh + 40) + 70), (64, 62, 72))
d = ImageDraw.Draw(out)
d.text((20, 16), os.environ.get("LR_TITLE", "LR-251: пешки по культурам (юг, восток, север)"), fill=(235, 225, 200), font=font(26))
for k, (label, t) in enumerate(tiles):
    x, y = 20 + (k % COLS) * (fw + 20), 60 + (k // COLS) * (fh + 40)
    d.text((x, y), label, fill=(210, 200, 180), font=font(18))
    big = t.resize((fw, fh), Image.NEAREST)
    out.paste(big, (x, y + 26), big)
out.save(dst)
