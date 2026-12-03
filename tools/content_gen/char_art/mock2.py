"""LR-183 pass 2 mock: each outfit/tool cut out of codex's edit of our bald base as a layer, then worn by a
figure with hair (body + layer + hair); animals and the centaur horse. Usage: python mock2.py <out.png> <scene.png>"""
import os, sys, numpy as np
from PIL import Image, ImageDraw, ImageFont
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'game_2d'))
import lpc_sheet as L
import make_ref as R
H = os.path.dirname(os.path.abspath(__file__))
FONT = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 22)
FB = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 26)
BG = (205, 191, 155, 255)
S = 3


def rgba(im):
    a = np.asarray(im.convert('RGB')).astype(int)
    mag = (a[..., 0] > 180) & (a[..., 1] < 90) & (a[..., 2] > 180)
    return np.dstack([a, np.where(mag, 0, 255)]).astype(np.uint8)


def load(p, k=4):
    if not os.path.exists(p): return None
    im = Image.open(p)
    return rgba(im.resize((im.width // k, im.height // k), Image.NEAREST))


def diff(base, ed):
    d = (np.abs(base[..., :3].astype(int) - ed[..., :3].astype(int)).sum(-1) > 30) & (ed[..., 3] > 0)
    out = ed.copy(); out[~d] = 0
    return out


def over(a, b):
    out = a.copy(); m = b[..., 3] > 0; out[m] = b[m]; return out


lpc = L.Lpc(L.Images(None))
def render(spec, poses, F=64):
    sh = R.sheet(lpc, spec, scale=1, poses=poses)
    return rgba(sh)
HAIR = {'m': ('short', 'full'), 'f': ('long', None)}

def figure_rows(key, mf):
    rows = []
    for kind, poses in (('walk', R.POSES), ('work', R.WORK)):
        ed = load(f'{H}/raw/{key}_{kind}.png')
        if ed is None: return None
        base = render(R.BASE['base_' + mf], poses)
        if ed.shape != base.shape: ed = np.asarray(Image.fromarray(ed).resize((base.shape[1], base.shape[0]), Image.NEAREST))
        lay = diff(base, ed)
        sp = dict(R.BASE['base_' + mf]); sp['hair'] = HAIR[mf][0]
        if HAIR[mf][1]: sp['beard'] = HAIR[mf][1]
        haired = render(sp, poses)
        hair = diff(base, haired)
        final = over(over(base, lay), hair)
        rows.append((ed, lay, final))
    return rows


ITEMS = [('peplos_f', 'f', 'Эллада: пеплос'), ('shenti_m', 'm', 'Нил: шенти и ожерелье'), ('kaftan_m', 'm', 'Степь: скифский кафтан'),
         ('apron_f', 'f', 'Север: платье-фартук'), ('axe_m', 'm', 'Инструмент: бронзовый топор')]
ORDER = [2, 3, 0, 1]   # S, E, N, W
blocks = []
for key, mf, title in ITEMS:
    r = figure_rows(key, mf)
    if r: blocks.append((title, r))

CW = 64 * S
W = 320 + 4 * (7 * CW + 24)
Hh = 80 + len(blocks) * 3 * (CW + 10) + len(blocks) * 30 + 3 * (96 * S + 40) + 40
img = Image.new('RGBA', (W, Hh), BG)
dr = ImageDraw.Draw(img)
dr.text((20, 16), 'LR-183, второй заход: в каждой группе стойка, 4 кадра шага и 2 кадра работы; направления Юг, Восток, Север, Запад; ×3', font=FB, fill=(40, 32, 24))
for gi, n in enumerate(['Юг', 'Восток', 'Север', 'Запад']):
    dr.text((320 + gi * (7 * CW + 24), 52), n, font=FONT, fill=(90, 70, 50))
y = 84
def cell(a, F, r, c):
    return Image.fromarray(np.ascontiguousarray(a[r * F:(r + 1) * F, c * F:(c + 1) * F]), 'RGBA')
for title, ((ew, lw, fw), (ek, lk, fk)) in blocks:
    dr.text((20, y), title, font=FB, fill=(40, 32, 24)); y += 30
    for li, (lab, aw, ak) in enumerate([('codex: правка', ew, ek), ('вырезанный слой', lw, lk), ('в игре (с волосами)', fw, fk)]):
        dr.text((40, y + CW // 2 - 12), lab, font=FONT, fill=(40, 32, 24))
        for gi, r in enumerate(ORDER):
            gx = 320 + gi * (7 * CW + 24)
            for c in range(7):
                a, cc = (aw, c) if c < 5 else (ak, c - 5)
                if li == 1: dr.rectangle((gx + c * CW + 3, y, gx + c * CW + CW - 3, y + CW), fill=(128, 128, 128))
                img.alpha_composite(cell(a, 64, r, cc).resize((CW, CW), Image.NEAREST), (gx + c * CW, y))
        y += CW + 10
for key, F, title in [('sheep', 64, 'Овца'), ('cattle', 96, 'Корова'), ('centaur_horse', 96, 'Кентавр')]:
    a = load(f'{H}/raw/{key}.png')
    if a is None: continue
    cols = a.shape[1] // F
    dr.text((20, y + F * S // 2 - 12), title, font=FB, fill=(40, 32, 24))
    for gi, r in enumerate(ORDER):
        gx = 320 + gi * (7 * CW + 24)
        for c in range(cols):
            img.alpha_composite(cell(a, F, r, c).resize((F * S, F * S), Image.NEAREST), (gx + c * (7 * CW // cols), y))
    y += F * S + 40
img = img.crop((0, 0, W, y + 10))
img.convert('RGB').save(sys.argv[1] if len(sys.argv) > 1 else 'mock2.png')
print('blocks', len(blocks))


def closeup(path, k=5):
    """Big frames: per outfit S stand, E walk, N stand, W work (in-game look), then the animals beside a person."""
    picks = [(2, 'walk', 0), (3, 'walk', 2), (0, 'walk', 0), (1, 'work', 1)]
    figs = []
    for key, mf, title in ITEMS:
        r = figure_rows(key, mf)
        if not r: continue
        (_, _, fw), (_, _, fk) = r
        figs.append((title, [cell(fw if kind == 'walk' else fk, 64, row, c) for row, kind, c in picks]))
    cw = 64 * k
    W = len(figs) * (2 * cw + 40) + 40
    im = Image.new('RGBA', (W, 2 * cw + 100 + 96 * 4 + 80), (112, 128, 70, 255))
    d = ImageDraw.Draw(im)
    for i, (title, fr) in enumerate(figs):
        x0 = 40 + i * (2 * cw + 40)
        d.text((x0, 14), title, font=FB, fill=(245, 236, 210))
        for j, f in enumerate(fr):
            im.alpha_composite(f.resize((cw, cw), Image.NEAREST), (x0 + (j % 2) * cw, 50 + (j // 2) * cw))
    # animals at game scale x4 next to a person (hair, peplos)
    y = 2 * cw + 80
    k2 = 4
    person = figs[0][1][0] if figs else None
    x = 40
    if person: im.alpha_composite(person.resize((64 * k2, 64 * k2), Image.NEAREST), (x, y + 32 * k2)); x += 64 * k2
    for key, F, r, c in [('sheep', 64, 3, 0), ('cattle', 96, 3, 1), ('horse_walk', 96, 3, 0), ('centaur_horse', 96, 3, 1)]:
        a = load(f'{H}/raw/{key}.png')
        if a is None: continue
        im.alpha_composite(cell(a, F, r, c).resize((F * k2, F * k2), Image.NEAREST), (x, y + (96 - F) * k2))
        x += F * k2 + 10
    im.crop((0, 0, W, y + 96 * k2 + 10)).convert('RGB').save(path)


if len(sys.argv) > 2: closeup(sys.argv[2])
