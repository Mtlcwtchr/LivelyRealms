# LR-193: pack the sliced UI art (out/<set>/, slice.py) into the game's content:
#   content/ui/art/<theme>.png  - an atlas of the frame's nine parts and the widgets
#   content/ui/art/<theme>.json - where each part lies, the frame's band and corner, the ends of the
#                                 stretchy plates (button, banner, bar, divider)
# and "art": "<theme>" into content/ui/themes/<theme>.json (src/client2d/theme2d reads it).
#   python slice.py <sets...> && python pack.py
import json, os
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))
DST = os.path.join(ROOT, "content", "ui", "art")
THEMES = os.path.join(ROOT, "content", "ui", "themes")
# the culture theme -> the art set (raw/<set>_*.png); the Slavic woodwork (approved 04.12) is the
# forest belt's, the Norse one the north's
SETS = {"hellenic": "hellenic", "egyptian": "egyptian", "assyrian": "assyrian", "steppe": "steppe",
        "forest": "slavic", "northern": "norse"}
FRAME = ["tl", "t", "tr", "l", "fill", "r", "bl", "b", "br"]
WIDGETS = ["button", "button_lit", "banner", "divider", "slot", "portrait", "bar", "close",
           "flourish", "crest", "arrows", "band"]
STRETCH = {"button": 0.3, "button_lit": 0.3, "banner": 0.3, "bar": 0.16, "divider": 0.08}
MIDS = {"divider": 0.36}   # a kept middle (the medallion), the line on both sides stretched


def ink(im):
    """the writing's colour on a plate: dark on a light middle, light on a dark one"""
    w, h = im.size
    px = [im.getpixel((x, y)) for x in range(w * 2 // 5, w * 3 // 5) for y in range(h // 3, h * 2 // 3)]
    px = [p for p in px if p[3] > 0] or [(0, 0, 0, 255)]
    lum = sum(0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2] for p in px) / len(px)
    return "#1c120a" if lum > 120 else "#f2e8d0"


def pack(theme, src):
    od = os.path.join(HERE, "out", src)
    meta = json.load(open(os.path.join(od, src + ".json"), encoding="utf-8"))
    if "frame" not in meta:
        return False
    parts = {}
    for n in FRAME:
        parts["frame_" + n] = Image.open(os.path.join(od, "parts", f"frame_{n}.png")).convert("RGBA")
    for n in WIDGETS:
        p = os.path.join(od, "parts", f"w_{n}.png")
        if os.path.exists(p):
            parts[n] = Image.open(p).convert("RGBA")
    # shelf packing, 1 px apart, rows no wider than 512
    W, x, y, row, rects = 512, 0, 0, 0, {}
    for n, im in sorted(parts.items(), key=lambda e: -e[1].height):
        if x + im.width > W:
            x, y, row = 0, y + row + 1, 0
        rects[n] = [x, y, im.width, im.height]
        x += im.width + 1
        row = max(row, im.height)
    atlas = Image.new("RGBA", (W, y + row))
    for n, (px, py, _, _) in rects.items():
        atlas.paste(parts[n], (px, py))
    os.makedirs(DST, exist_ok=True)
    atlas.save(os.path.join(DST, theme + ".png"), optimize=True)
    f = meta["frame"]
    out = {
        "_doc": "LR-193: UI art of the culture theme (tools/content_gen/ui_art, codex). parts: [x, y, w, h] in "
                "image; frame_*: the 9-slice of a window frame (corner: the corners' side, top/bottom/left/right: "
                "the bands; edges tile along); inks: the writing on a plate; ends: how wide each end of a stretchy plate stays; mids: a middle kept whole (the rest between stretched); scale: screen px "
                "an art px at the 1920x1080 design (times the UI scale).",
        "image": theme + ".png",
        "set": src,
        "scale": 1,
        "frame": {k: f[k] for k in ("corner", "top", "bottom", "left", "right")} | {"panel": f["panel"]},
        "parts": rects,
        "ends": {n: max(2, round(parts[n].width * k)) for n, k in STRETCH.items() if n in parts},
        "mids": {n: max(2, round(parts[n].width * k)) for n, k in MIDS.items() if n in parts},
        "inks": {n: ink(parts[n]) for n in ("button", "button_lit", "banner") if n in parts},
    }
    with open(os.path.join(DST, theme + ".json"), "w", encoding="utf-8") as fp:
        json.dump(out, fp, ensure_ascii=False, indent=1)
    # the theme names its art
    tp = os.path.join(THEMES, theme + ".json")
    tj = json.load(open(tp, encoding="utf-8"))
    if tj.get("art") != theme:
        tj["art"] = theme
        with open(tp, "w", encoding="utf-8") as fp:
            json.dump(tj, fp, ensure_ascii=False, indent=1)
            fp.write("\n")
    print(theme, "<-", src, atlas.size)
    return True


if __name__ == "__main__":
    for theme, src in SETS.items():
        if os.path.exists(os.path.join(HERE, "out", src, src + ".json")):
            pack(theme, src)
        else:
            print(theme, "<-", src, ": not sliced yet")
