"""LR-183: how the game draws codex's outfits/tools (lpc_sheet.py, the Python twin of lpc2d.cpp): a sheet of
figures, each S stand, E walk, N stand, W work. Usage: python preview.py <out.png> [people:culture:outfit:sex[:tool]] ..."""
import os, sys
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'game_2d'))
import lpc_sheet as L
FONT = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 13)
POSES = [('S', {'step': -1}), ('E', {'step': 1}), ('N', {'step': -1}), ('W', {'step': -1, 'work': 1, 'swing': 1}), ('S', {'step': -1, 'work': 1, 'swing': 0})]


def main():
    lpc = L.Lpc(L.Images(None))
    figs = []
    for a in sys.argv[2:]:
        p = a.split(':')
        figs.append(dict(people=p[0], culture=p[1], slot='daily', outfit=p[2], fem=p[3] == 'f', child=False, v=int(p[5]) if len(p) > 5 else 0,
                         **({'tool': p[4]} if len(p) > 4 and p[4] else {})))
    k, Fm = 3, 96
    W = len(POSES) * Fm * k
    img = Image.new('RGBA', (W + 200, len(figs) * Fm * k), (112, 128, 70, 255))
    d = ImageDraw.Draw(img)
    for r, s in enumerate(figs):
        pc = lpc.place(s)
        d.text((W + 6, r * Fm * k + 40), f"{s['people']}\n{s['outfit']} {'f' if s['fem'] else 'm'}\n{s.get('tool', '')}", font=FONT, fill=(245, 236, 210))
        for c, (side, pose) in enumerate(POSES):
            px = lpc.frame(s, side, pose)
            if px is None: continue
            im = Image.new('RGBA', (pc['frame'], pc['frame'])); im.putdata(px)
            im = im.resize((im.width * k, im.height * k), Image.NEAREST)
            img.alpha_composite(im, (c * Fm * k + (Fm * k - im.width) // 2, r * Fm * k + Fm * k - 8 - round(pc['ay']) * k))
    img.save(sys.argv[1])


if __name__ == '__main__':
    main()
