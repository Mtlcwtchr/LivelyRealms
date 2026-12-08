"""LR-256: approval sheet of decor.py renders (pixelized), grouped by section, labelled.

  python decor_sheet.py gbuf_dir out.png [scale]
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pixel_decor  # noqa: E402

SECTIONS = [("stone", "Камни, валуны, россыпи, руины"), ("trees", "Деревья (масштаб игры 32 px/м)"), ("plants", "Кусты, фолиаж, цветы"),
            ("wood", "Ветки, хворост, брёвна, пни"), ("stations", "Станции (рабочие места)"), ("items", "Предметы")]
BG = (112, 134, 64, 255)
INK = (240, 232, 210)
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"


def catalog_rows():
    # parse CATALOG without importing bpy
    import ast
    src = open(os.path.join(os.path.dirname(__file__), "decor.py"), encoding="utf-8").read()
    i = src.index("CATALOG = [")
    j = src.index("\n]\n", i)
    rows = []
    for line in src[i:j].splitlines()[1:]:
        line = line.strip()
        if not line.startswith("("):
            continue
        import re
        mm = re.match(r'\("([^"]+)", "([^"]+)", .*"(\w+)"\),?$', line)
        key, label, sec = mm.groups()
        rows.append((key, label, sec))
    return rows


def main(g, dst, scale=3):
    f = ImageFont.truetype(FONT, 22); fh = ImageFont.truetype(FONT, 30)
    rows = catalog_rows()
    tiles = {}
    for key, label, sec in rows:
        im = Image.fromarray(pixel_decor.pixelize(os.path.join(g, key), 0.4 if sec == "trees" else 0.12), "RGBA")
        k = scale * (2 if sec == "trees" else 1)  # trees are rendered at half density: same metres per screen pixel
        tiles[key] = im.resize((im.width * k, im.height * k), Image.NEAREST)
    W = 2400
    pad = 28
    blocks = []
    for sec, title in SECTIONS:
        items = [(k, l) for k, l, s in rows if s == sec]
        lines, cur, cw = [], [], 0
        for k, l in items:
            w = tiles[k].width + pad
            if cur and cw + w > W - pad:
                lines.append(cur); cur, cw = [], 0
            cur.append((k, l)); cw += w
        if cur:
            lines.append(cur)
        blocks.append((title, lines))
    H = pad
    for title, lines in blocks:
        H += 50 + sum(max(tiles[k].height for k, _ in ln) + 40 + pad for ln in lines)
    sheet = Image.new("RGBA", (W, H + 60), BG)
    d = ImageDraw.Draw(sheet)
    y = pad
    for title, lines in blocks:
        d.text((pad, y), title, font=fh, fill=INK); y += 50
        for ln in lines:
            hmax = max(tiles[k].height for k, _ in ln)
            x = pad
            for k, l in ln:
                t = tiles[k]
                sheet.alpha_composite(t, (x, y + hmax - t.height))
                tw = d.textlength(l, font=f)
                d.text((x + (t.width - tw) / 2, y + hmax + 6), l, font=f, fill=INK)
                x += t.width + pad
            y += hmax + 40 + pad
    d.text((pad, y), "LR-256 · всё процедурно: модели кодом в Blender → пиксельный материал (полосы света, контур, тени), без текстур и ИИ-картинок",
           font=f, fill=INK)
    sheet.save(dst)
    print(dst, sheet.size)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], int(sys.argv[3]) if len(sys.argv) > 3 else 3)
