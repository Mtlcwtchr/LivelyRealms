# LR-193: a mock screen per culture from the sliced pieces (out/<theme>/), for the user's approval.
#   python mock.py <out.png> <bg.png|-> theme [theme...]   -> the screens side by side in a column
import json, os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont, ImageOps

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = os.path.join(HERE, "..", "..", "..", "assets", "fonts")
HEAD = {"hellenic": "Forum-Regular.ttf", "egyptian": "CormorantSC-SemiBold.ttf", "assyrian": "AlegreyaSC-Medium.ttf",
        "steppe": "RuslanDisplay-Regular.ttf", "slavic": "KellySlab-Regular.ttf", "norse": "KellySlab-Regular.ttf", "celtic": "KellySlab-Regular.ttf"}
WORDS = {"hellenic": ("Ойкос Ксанфидов", "Ликомед, сын Ксанфа"), "egyptian": ("Пер Нехту", "Неферхотеп"),
         "assyrian": ("Бит Адапы", "Набу-нацир"), "steppe": ("Ставка рода Колаксая", "Ариант"),
         "slavic": ("Двор рода Бера", "Ратмир, сын Бера"), "norse": ("Двор Хальвдана", "Хальвдан"), "celtic": ("Род Бренна", "Бренн")}
W, H, S = 1920, 1080, 1   # the screen, screen px an art px


def part(theme, name):
    p = os.path.join(HERE, "out", theme, "parts", name + ".png")
    return Image.open(p).convert("RGBA") if os.path.exists(p) else None


def up(im, s=S):
    return im.resize((im.width * s, im.height * s), Image.NEAREST)


def tile(dst, im, x, y, w, h):
    if im is None or w <= 0 or h <= 0:
        return
    for yy in range(y, y + h, im.height):
        for xx in range(x, x + w, im.width):
            c = im.crop((0, 0, min(im.width, x + w - xx), min(im.height, y + h - yy)))
            dst.alpha_composite(c, (xx, yy))


def nine(dst, theme, meta, x, y, w, h):
    f = meta["frame"]
    P = {k: part(theme, "frame_" + k) for k in ("tl", "tr", "bl", "br", "t", "b", "l", "r", "fill")}
    P = {k: up(v) if v is not None else None for k, v in P.items()}
    t, b, l, r, c = (f[k] * S for k in ("top", "bottom", "left", "right", "corner"))
    ImageDraw.Draw(dst).rectangle((x + l // 2, y + t // 2, x + w - r // 2, y + h - b // 2), fill=f["panel"])
    tile(dst, P["fill"], x + l, y + t, w - l - r, h - t - b)
    tile(dst, P["t"], x + c, y, w - 2 * c, t)
    tile(dst, P["b"], x + c, y + h - b, w - 2 * c, b)
    tile(dst, P["l"], x, y + c, l, h - 2 * c)
    tile(dst, P["r"], x + w - r, y + c, r, h - 2 * c)
    for k, px, py in (("tl", x, y), ("tr", x + w - c, y), ("bl", x, y + h - c), ("br", x + w - c, y + h - c)):
        if P[k] is not None:
            dst.alpha_composite(P[k], (px, py))
    return (x + l, y + t, x + w - r, y + h - b)


def put(dst, im, cx, cy, s=S):
    if im is None:
        return (cx, cy, cx, cy)
    im = up(im, s)
    x, y = int(cx - im.width / 2), int(cy - im.height / 2)
    dst.alpha_composite(im, (x, y))
    return (x, y, x + im.width, y + im.height)


def three(dst, im, cx, cy, w, s=S):
    """a plate stretched to w: the ends kept, the plain middle column repeated"""
    if im is None:
        return (cx, cy, cx, cy)
    im = up(im, s)
    e = im.width * 3 // 10
    w = max(int(w), 2 * e + 2)
    x, y = int(cx - w / 2), int(cy - im.height / 2)
    dst.alpha_composite(im.crop((0, 0, e, im.height)), (x, y))
    dst.alpha_composite(im.crop((im.width - e, 0, im.width, im.height)), (x + w - e, y))
    mid = im.crop((im.width // 2 - 2, 0, im.width // 2 + 2, im.height))
    tile(dst, mid, x + e, y, w - 2 * e, im.height)
    return (x, y, x + w, y + im.height)


def ink(meta):
    p = meta["frame"]["panel"]
    v = int(p[1:3], 16) + int(p[3:5], 16) + int(p[5:7], 16)
    return ("#24180c", "#6a5532") if v > 400 else ("#f0e4cc", "#b8a384")


def screen(theme, bg):
    meta = json.load(open(os.path.join(HERE, "out", theme, theme + ".json"), encoding="utf-8"))
    im = Image.new("RGBA", (W, H), "#202020")
    if bg is not None:
        im.alpha_composite(ImageOps.fit(bg, (W, H)).convert("RGBA").filter(ImageFilter.GaussianBlur(2)))
        im.alpha_composite(Image.new("RGBA", (W, H), (0, 0, 0, 70)))
    d = ImageDraw.Draw(im)
    fh = ImageFont.truetype(os.path.join(FONTS, HEAD[theme]), 30)
    ft = ImageFont.truetype(os.path.join(FONTS, "Tiny5-Regular.ttf"), 16)
    fb = ImageFont.truetype(os.path.join(FONTS, HEAD[theme]), 20)
    c1, c2 = ink(meta)
    title, hero = WORDS[theme]
    # screen corners: the flourish, mirrored
    fl = part(theme, "w_flourish")
    if fl is not None:
        put(im, fl, fl.width / 2 + 8, fl.height / 2 + 8)
        put(im, ImageOps.mirror(fl), W - fl.width / 2 - 8, fl.height / 2 + 8)
    # the bottom HUD: the band, a small framed bar of eight slots
    band = part(theme, "w_band")
    if band is not None:
        tile(im, band, 0, H - band.height, W, band.height)
    sl = part(theme, "w_slot")
    hx0, hy0, hx1, hy1 = nine(im, theme, meta, W // 2 - 330, H - band.height - 120 if band is not None else H - 140, 660, 112)
    if sl is not None:
        for i in range(8):
            put(im, sl, hx0 + 36 + i * ((hx1 - hx0 - 40) / 8) , (hy0 + hy1) / 2)
            d.text((hx0 + 14 + i * ((hx1 - hx0 - 40) / 8), hy0 + 2), str(i + 1), font=ft, fill=c2)
    # the window
    x0, y0, x1, y1 = nine(im, theme, meta, 380, 110, 1160, 700)
    bn = part(theme, "w_banner")
    if bn is not None:
        bx = three(im, bn, (x0 + x1) / 2, 112, max(fh.getlength(title) + bn.width * 0.9, bn.width), 1)
        mc = bn.convert("RGB").getpixel((bn.width // 2, bn.height * 2 // 3))
        d.text(((bx[0] + bx[2]) / 2, (bx[1] + bx[3]) / 2 + bn.height * 0.12), title, font=fh,
               fill=ink({"frame": {"panel": "#%02x%02x%02x" % mc}})[0], anchor="mm")
    cl = part(theme, "w_close")
    put(im, cl, x1 - 6, y0 + 6)
    # portrait + crest on the left
    pr = part(theme, "w_portrait")
    pb = put(im, pr, x0 + 110, y0 + 120, 2)
    cr = part(theme, "w_crest")
    cb = put(im, cr, x0 + 110, pb[3] + 90, 2)
    d.text((x0 + 110, cb[3] + 24), hero, font=fb, fill=c1, anchor="mm")
    # bars
    bar = part(theme, "w_bar")
    tx = x0 + 240
    for i, (lab, v, col) in enumerate((("ЗДОРОВЬЕ", .8, "#b8402a"), ("СИЛЫ", .55, "#c9a23a"), ("ДУХ", .4, "#4f7fa8"))):
        yy = y0 + 60 + i * 64
        d.text((tx, yy - 30), lab, font=ft, fill=c2)
        if bar is not None:
            bb = three(im, bar, tx + 220, yy, 440, 1)
            ih = (bb[3] - bb[1]) // 4
            inner = (bb[0] + bar.width * 0.14, yy - ih / 2, bb[2] - bar.width * 0.14, yy + ih / 2)
            d.rectangle((inner[0], inner[1], inner[0] + (inner[2] - inner[0]) * v, inner[3]), fill=col)
    # divider across, the slots under it
    dv = part(theme, "w_divider")
    three(im, dv, (tx + x1) / 2, y0 + 250, x1 - tx - 40, 1)
    d.text((tx, y0 + 280), "СНАРЯЖЕНИЕ", font=ft, fill=c2)
    if sl is not None:
        for i in range(8):
            put(im, sl, tx + sl.width / 2 + i * (sl.width + 12), y0 + 340)
    # text lines
    for i, line in enumerate(("Старший сын держит очаг и могилы предков.", "Наказ поселению: починить стену у источника.")):
        d.text((tx, y0 + 400 + i * 30), line, font=fb, fill=c1)
    # buttons
    bt, bl = part(theme, "w_button"), part(theme, "w_button_lit")
    for i, (lab, b) in enumerate((("Наказ", bt), ("Указ", bl), ("Отмена", bt))):
        if b is None:
            continue
        bb = three(im, b, tx + 100 + i * 230, y1 - 50, 210, 1)
        d.text(((bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2), lab, font=fb, fill=c1, anchor="mm")
    ar = part(theme, "w_arrows")
    put(im, ar, x1 - 60, y1 - 50)
    d.text((14, 14 + (fl.height if fl is not None else 0)), theme, font=ft, fill="#ffffff")
    return im


def main():
    out, bgp, themes = sys.argv[1], sys.argv[2], sys.argv[3:]
    bg = Image.open(bgp) if bgp != "-" else None
    ims = [screen(t, bg) for t in themes]
    sheet = Image.new("RGBA", (W, H * len(ims)))
    for i, s in enumerate(ims):
        sheet.alpha_composite(s, (0, i * H))
    sheet.convert("RGB").save(out)
    print(out)


if __name__ == "__main__":
    main()
