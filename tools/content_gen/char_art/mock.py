"""LR-183: probe mock: our LPC now / codex edit / codex design / extracted clothing layer / horse; and a small scene."""
import sys, numpy as np
from PIL import Image, ImageDraw, ImageFont
H = __file__.rsplit('/', 1)[0] if '/' in __file__ else '.'
FONT = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf', 22)
FB = ImageFont.truetype('/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf', 26)
BG = (205, 191, 155)


def load(p, k=4):
    im = Image.open(p).convert('RGB')
    im = im.resize((im.width // k, im.height // k), Image.NEAREST)
    a = np.asarray(im).astype(int)
    mag = (a[..., 0] > 200) & (a[..., 1] < 60) & (a[..., 2] > 200)
    rgba = np.dstack([a, np.where(mag, 0, 255)]).astype(np.uint8)
    return Image.fromarray(rgba, 'RGBA')


def cells(sheet, F, cols=5):
    return [[sheet.crop((c * F, r * F, c * F + F, r * F + F)) for c in range(cols)] for r in range(4)]


ref = cells(load(f'{H}/ref/ref_hellene_f.png'), 64)
edit = cells(load(f'{H}/raw/peplos_edit.png'), 64)
des = cells(load(f'{H}/raw/peplos_design.png'), 64)
horse = cells(load(f'{H}/raw/horse_walk.png'), 96)
cent = cells(load(f'{H}/ref/ref_centaur_m.png'), 96)

# clothing layer = pixels of the edit that differ from our sheet
def layer(a, b):
    A, B = np.asarray(a).astype(int), np.asarray(b).astype(int)
    d = (np.abs(A[..., :3] - B[..., :3]).sum(-1) > 30) & (B[..., 3] > 0)
    out = B.copy(); out[~d] = 0
    return Image.fromarray(out.astype(np.uint8), 'RGBA')
lay = [[layer(ref[r][c], edit[r][c]) for c in range(5)] for r in range(4)]

S = 3
ORDER = [2, 3, 0, 1]   # S, E, N, W
rows = [('Сейчас (наш LPC)', ref, 64), ('codex: правка нашего листа', edit, 64), ('Слой одежды из правки', lay, 64),
        ('codex: дизайн-лист', des, 64), ('codex: лошадь', horse, 96), ('Сейчас: кентавр', cent, 96)]
LW = 300
W = LW + 4 * 5 * 64 * S // 1 + 4 * 20
y = 70
heights = [F * S + 40 for _, _, F in rows]
img = Image.new('RGBA', (LW + 4 * (5 * 64 * S + 30), 70 + sum(heights) + 20), BG + (255,))
dr = ImageDraw.Draw(img)
dr.text((20, 18), 'LR-183 проба: стойка + 4 кадра шага; направления Юг, Восток, Север, Запад; масштаб ×3', font=FB, fill=(40, 32, 24))
for name, cl, F in rows:
    dr.text((20, y + F * S // 2 - 12), name, font=FONT, fill=(40, 32, 24))
    for gi, r in enumerate(ORDER):
        gx = LW + gi * (5 * 64 * S + 30)
        if y == 70: dr.text((gx, 52), ['Юг', 'Восток', 'Север', 'Запад'][gi], font=FONT, fill=(90, 70, 50))
        for c in range(5):
            fr = cl[r][c].resize((F * S, F * S), Image.NEAREST)
            x = gx + c * 64 * S + (64 * S - F * S) // 2
            if name.startswith('Слой'):
                dr.rectangle((gx + c * 64 * S + 4, y, gx + c * 64 * S + 64 * S - 4, y + F * S), fill=(120, 120, 120))
            img.alpha_composite(fr, (x, y))
    y += F * S + 40
img.convert('RGB').save(sys.argv[1] if len(sys.argv) > 1 else 'mock_probe.png')

# a small scene at game-ish scale x2: now vs codex, side by side on grass
sc = Image.new('RGBA', (900, 300), (112, 128, 70, 255))
d2 = ImageDraw.Draw(sc)
rnd = np.random.default_rng(3)
for _ in range(900):
    x, yy = rnd.integers(0, 900), rnd.integers(0, 300)
    d2.point((int(x), int(yy)), fill=(96, 112, 58))
def put(fr, x, foot, F):
    f = fr.resize((F * 2, F * 2), Image.NEAREST); sc.alpha_composite(f, (x, foot - (F - 3) * 2 if F == 64 else foot - 88 * 2))
put(ref[2][0], 40, 200, 64); put(ref[3][2], 150, 210, 64); put(cent[3][1], 230, 250, 96)
d2.text((40, 260), 'сейчас', font=FONT, fill=(240, 230, 200))
put(edit[2][0], 470, 200, 64); put(des[3][2], 560, 210, 64); put(horse[3][1], 640, 250, 96)
d2.text((470, 260), 'codex', font=FONT, fill=(240, 230, 200))
sc.convert('RGB').save((sys.argv[2] if len(sys.argv) > 2 else 'mock_scene.png'))
