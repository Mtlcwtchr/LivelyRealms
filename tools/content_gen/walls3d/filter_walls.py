"""LR-179: pixel filter + atlas for the wall modules rendered by render_walls.py.

  python filter_walls.py <raw dir> <kit glTF dir> <content/sprites_2d dir> [contact sheet png]

Per material: one shared palette (14 colours + 2 outline darks), no dither, hard alpha,
1 px dark outline only along the top edge and around openings (never on the side ends,
so neighbouring modules join without seams). Packs walls3d.png + walls3d.json and two
seamless 32x32 roof textures (roof_tile from the kit's round tiles, roof_thatch procedural).
"""
import sys, os, json, math
import numpy as np
from PIL import Image

RAW, KIT, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
SHEET = sys.argv[4] if len(sys.argv) > 4 else None
MATS = ['wood', 'daub', 'stone']
KINDS = ['wall', 'window', 'door']
PAL_N = 14
anchors = json.load(open(os.path.join(RAW, 'anchors.json')))


def load(mod, k):
    c = np.asarray(Image.open(os.path.join(RAW, f'{mod}_{k}.png')).convert('RGBA')).copy()
    m = np.asarray(Image.open(os.path.join(RAW, f'{mod}_{k}_mask.png')).convert('RGBA'))
    a = c[..., 3] >= 128
    c[..., 3] = np.where(a, 255, 0)
    role = np.zeros(a.shape, np.uint8)           # 0 none, 1 wall, 2 opening
    role[(m[..., 3] >= 128) & (m[..., 0] > 127)] = 1
    role[(m[..., 3] >= 128) & (m[..., 1] > 127)] = 2
    role[~a] = 0
    return c, role


def make_palette(pixels, n, grade):
    """Median-cut palette of n colours from Nx3 pixels, then a warm RPG grade."""
    side = int(math.ceil(math.sqrt(len(pixels))))
    buf = np.zeros((side * side, 3), np.uint8)
    buf[:len(pixels)] = pixels
    buf[len(pixels):] = pixels[0]
    q = Image.fromarray(buf.reshape(side, side, 3)).quantize(n, method=Image.Quantize.MEDIANCUT,
                                                              dither=Image.Dither.NONE)
    pal = np.array(q.getpalette()[:n * 3], np.float32).reshape(n, 3)
    pal = grade(pal)
    darkest = pal[np.argmin(pal.sum(1))]
    outline = [darkest * 0.55, darkest * 0.8]
    return np.clip(np.vstack([pal] + outline), 0, 255).astype(np.uint8)


def grade_for(mat):
    def g(p):
        p = p.copy()
        lum = p.mean(1, keepdims=True)
        sat = {'wood': 1.15, 'daub': 1.05, 'stone': 0.85}[mat]
        p = lum + (p - lum) * sat
        p *= np.array({'wood': [1.04, 0.98, 0.9], 'daub': [1.03, 1.0, 0.94],
                       'stone': [1.0, 0.98, 0.95]}[mat], np.float32)
        return np.clip(p, 0, 255)
    return g


def nearest(rgb, pal):
    d = ((rgb[:, None, :].astype(np.int32) - pal[None, :, :].astype(np.int32)) ** 2).sum(-1)
    return d.argmin(1)


def filter_view(c, role, pal):
    a = c[..., 3] == 255
    out = np.zeros_like(c)
    idx = nearest(c[a][:, :3], pal[:PAL_N])
    out[a, :3] = pal[idx]
    out[a, 3] = 255
    # outline: top edge (transparent above) and wall pixels touching an opening
    above = np.zeros_like(a); above[1:] = a[:-1]
    top = a & ~above
    opening = role == 2
    nb = np.zeros_like(a)
    nb[1:] |= opening[:-1]; nb[:-1] |= opening[1:]
    nb[:, 1:] |= opening[:, :-1]; nb[:, :-1] |= opening[:, 1:]
    rim = (role == 1) & nb
    edge = top | rim
    out[edge, :3] = pal[PAL_N]
    return out


def crop(img):
    ys, xs = np.nonzero(img[..., 3])
    x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    return img[y0:y1, x0:x1], x0, y0


# ---------- walls
sprites = {}
palettes = {}
for mat in MATS:
    raws = {}
    px = []
    for kind in KINDS:
        mod = f'{mat}_{kind}'
        raws[mod] = [load(mod, k) for k in range(8)]
        for c, _ in raws[mod]:
            px.append(c[c[..., 3] == 255][:, :3])
    pal = make_palette(np.vstack(px), PAL_N, grade_for(mat))
    palettes[mat] = pal
    for mod, views in raws.items():
        sprites[mod] = []
        for k, (c, role) in enumerate(views):
            img, x0, y0 = crop(filter_view(c, role, pal))
            ax, ay = anchors[mod][k]
            sprites[mod].append((img, int(math.floor(ax)) - int(x0), int(math.floor(ay)) - int(y0)))


# ---------- roof textures (32x32 = 2 x 2 m at 16 px/m, seen straight down the slope)
def quantize_tex(rgb, n, grade=None):
    pal = make_palette(rgb.reshape(-1, 3), n, grade or (lambda p: p))[:n]
    idx = nearest(rgb.reshape(-1, 3), pal)
    out = np.zeros((rgb.shape[0], rgb.shape[1], 4), np.uint8)
    out[..., :3] = pal[idx].reshape(rgb.shape)
    out[..., 3] = 255
    return out


def roof_tile():
    t = Image.open(os.path.join(KIT, 'T_RoundTiles_BaseColor.png')).convert('RGB')
    t = np.asarray(t.resize((32, 32), Image.BOX)).astype(np.float32)
    lum = t.mean(2, keepdims=True)
    t = lum + (t - lum) * 0.8
    t *= np.array([0.86, 0.74, 0.72])         # kit tiles are orange: pull to red-brown
    return quantize_tex(np.clip(t, 0, 255).astype(np.uint8), 10)


def periodic_noise(shape, cells, rng):
    h, w = shape
    g = rng.random((cells[0], cells[1]))
    y = np.arange(h) * cells[0] / h; x = np.arange(w) * cells[1] / w
    y0 = np.floor(y).astype(int); x0 = np.floor(x).astype(int)
    fy = (y - y0)[:, None]; fx = (x - x0)[None, :]
    fy = fy * fy * (3 - 2 * fy); fx = fx * fx * (3 - 2 * fx)
    y1 = (y0 + 1) % cells[0]; x1 = (x0 + 1) % cells[1]
    a = g[y0][:, x0]; b = g[y0][:, x1]; c = g[y1][:, x0]; d = g[y1][:, x1]
    return a * (1 - fx) * (1 - fy) + b * fx * (1 - fy) + c * (1 - fx) * fy + d * fx * fy


def roof_thatch():
    rng = np.random.default_rng(179)
    n = 32
    strands = periodic_noise((n, n), (2, 16), rng)          # long vertical straw strands
    fine = periodic_noise((n, n), (8, 32), rng)
    v = 0.55 * strands + 0.3 * fine
    y = np.arange(n)[:, None] % 8                           # 4 courses per 2 m, shadow under each
    v = v - np.where(y >= 6, 0.28, 0.0) - np.where(y == 0, -0.08, 0.0)
    v = (v - v.min()) / (v.max() - v.min())
    dark = np.array([78, 56, 30], np.float32); light = np.array([214, 178, 104], np.float32)
    rgb = dark + (light - dark) * v[..., None]
    return quantize_tex(rgb.astype(np.uint8), 10)


textures = {'roof_tile': roof_tile(), 'roof_thatch': roof_thatch()}

# ---------- pack atlas: one row per module (8 views), textures in the last row
order = [f'{m}_{k}' for m in MATS for k in KINDS]
rows, y, width = [], 1, 1
for mod in order:
    x = 1; hmax = 0; rects = []
    for img, ax, ay in sprites[mod]:
        h, w = img.shape[:2]
        rects.append((x, y, int(w), int(h), ax, ay)); x += w + 1; hmax = max(hmax, h)
    rows.append(rects); width = max(width, x); y += hmax + 1
tex_rects = {}
x = 1
for name, img in textures.items():
    tex_rects[name] = (x, y, 32, 32); x += 33
width = max(width, x); y += 33
atlas = np.zeros((y, width, 4), np.uint8)
meta_mods = {}
for mod, rects in zip(order, rows):
    views = []
    for (img, _, _), (x, yy, w, h, ax, ay) in zip(sprites[mod], rects):
        atlas[yy:yy + h, x:x + w] = img
        views.append({'x': x, 'y': yy, 'w': w, 'h': h, 'ax': ax, 'ay': ay})
    meta_mods[mod] = {'views': views}
for name, (x, yy, w, h) in tex_rects.items():
    atlas[yy:yy + h, x:x + w] = textures[name]
os.makedirs(OUT, exist_ok=True)
Image.fromarray(atlas).save(os.path.join(OUT, 'walls3d.png'))
meta = {
    '_doc': ('Wall modules 1 m wide along X (east-west), 3 m tall, rendered from 3D in 8 views. '
             'View k: camera turned k*45 deg clockwise seen from above; k=0 looks from south to north '
             '(front face, which faces south/-Y). A module turned by t*90 deg counter-clockwise is '
             'drawn with view (k + 2t) % 8. x,y,w,h: rect in the atlas; ax,ay: pixel inside the '
             'sprite of the module ground centre. Each module has 1/16 m overlap at both ends. '
             'Heights already stretched by vertical_scale. Textures: seamless 32x32 roof tops, '
             '16 px per metre. Generated by tools/content_gen/walls3d (LR-179).'),
    'image': 'walls3d.png',
    'px_per_m': 16,
    'pitch_deg': 42,
    'vertical_scale': 1.4,
    'height_m': 3.0,
    'modules': meta_mods,
    'textures': {n: {'x': r[0], 'y': r[1], 'w': r[2], 'h': r[3]} for n, r in tex_rects.items()},
    'source': ('Quaternius Medieval Village MegaKit (Standard), CC0 1.0 (public domain), '
               'https://quaternius.com. daub: Wall_Plaster_WoodGrid / Wall_Plaster_Window_Thin_Round / '
               'Wall_Plaster_Door_Flat; stone: Wall_UnevenBrick_*; wood: the plaster walls retextured '
               'as boards (the kit has no wooden wall); windows Window_Thin_Round1, doors Door_1_Flat; '
               'roof_tile from T_RoundTiles_BaseColor; roof_thatch procedural.'),
}
json.dump(meta, open(os.path.join(OUT, 'walls3d.json'), 'w'), indent=1)
print('atlas', atlas.shape[1], 'x', atlas.shape[0])

# ---------- contact sheet
if SHEET:
    Z = 3
    def screen(k, p):
        yaw = -math.radians(45 * k); pt = math.radians(42)
        c, s = math.cos(yaw), math.sin(yaw)
        right = (c, s, 0.0)
        up0 = (0.0, math.sin(pt), math.cos(pt))
        up = (c * up0[0] - s * up0[1], s * up0[0] + c * up0[1], up0[2])
        fwd0 = (0.0, math.cos(pt), -math.sin(pt))
        fwd = (c * fwd0[0] - s * fwd0[1], s * fwd0[0] + c * fwd0[1], fwd0[2])
        dot = lambda a, b: sum(i * j for i, j in zip(a, b))
        return 16 * dot(p, right), -16 * dot(p, up), dot(p, fwd)

    def house(mat, k=1):
        # 6 x 4 m: (module kind, centre, turn t (front faces south/east/north/west))
        mods = []
        south = {-1.5: 'window', 0.5: 'door', 1.5: 'window'}
        for i in range(6):
            x = -2.5 + i
            mods.append((south.get(x, 'wall'), (x, -2, 0), 0))
            mods.append(('wall', (x, 2, 0), 2))
        for j in range(4):
            yy = -1.5 + j
            mods.append(('wall', (3, yy, 0), 1))
            mods.append(('wall', (-3, yy, 0), 3))
        items = []
        for kind, p, t in mods:
            sx, sy, depth = screen(k, p)
            v = meta_mods[f'{mat}_{kind}']['views'][(k + 2 * t) % 8]
            items.append((-depth, sx - v['ax'], sy - v['ay'], v))
        items.sort(key=lambda i: i[0])
        x0 = min(i[1] for i in items); y0 = min(i[2] for i in items)
        x1 = max(i[1] + i[3]['w'] for i in items); y1 = max(i[2] + i[3]['h'] for i in items)
        im = Image.new('RGBA', (int(x1 - x0) + 4, int(y1 - y0) + 4), (0, 0, 0, 0))
        src = Image.fromarray(atlas)
        for _, sx, sy, v in items:
            spr = src.crop((v['x'], v['y'], v['x'] + v['w'], v['y'] + v['h']))
            im.alpha_composite(spr, (int(round(sx - x0)) + 2, int(round(sy - y0)) + 2))
        return im

    cell_w = max(v['w'] for m in meta_mods.values() for v in m['views']) + 4
    cell_h = max(v['h'] for m in meta_mods.values() for v in m['views']) + 4
    houses = [house(m) for m in MATS]
    hw = max(h.width for h in houses) + 6
    W = cell_w * 8 + 8 + hw + 40
    Hh = max(cell_h * 9, sum(h.height + 6 for h in houses) + 40)
    bg = (96, 112, 84, 255)
    sheet = Image.new('RGBA', (W, Hh), bg)
    src = Image.fromarray(atlas)
    for r, mod in enumerate(order):
        for k, v in enumerate(meta_mods[mod]['views']):
            spr = src.crop((v['x'], v['y'], v['x'] + v['w'], v['y'] + v['h']))
            ox = k * cell_w + 2 + (cell_w // 2 - v['ax'])
            oy = r * cell_h + 2 + (cell_h - 6 - v['ay'])
            sheet.alpha_composite(spr, (max(0, ox), max(0, oy)))
    yy = 4
    for h in houses:
        sheet.alpha_composite(h, (cell_w * 8 + 12, yy)); yy += h.height + 6
    rx = cell_w * 8 + 12
    for i, name in enumerate(textures):
        t = Image.fromarray(textures[name])
        tile = Image.new('RGBA', (64, 64))
        for a in (0, 32):
            for b in (0, 32):
                tile.paste(t, (a, b))
        sheet.alpha_composite(tile, (rx + i * 70, yy + 4))
    sheet = sheet.resize((sheet.width * Z, sheet.height * Z), Image.NEAREST)
    os.makedirs(os.path.dirname(SHEET), exist_ok=True)
    sheet.save(SHEET)
    print('sheet', SHEET, sheet.size)
