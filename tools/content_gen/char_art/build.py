"""LR-183: codex sheets (raw/) -> our LPC layers.

Clothing and tools: raw/<key>_walk.png / _work.png are codex's edits of our bald base sheets (make_ref.py).
The difference to the base is the item; it is split into the headwear (worn over the hair) and the rest, and
each into up to 4 colour parts (each part is restyled to 3 tones of its colour like any LPC layer). Written as
LPC-layout sheets (walk 9x4, slash 6x4 frames of 64) into <lpc root>/gen/<layer>/, and the layers and the
"gen" section of content/sprites_2d/lpc2d.json are rewritten (python build.py --json).
Animals: raw/an_<kind>.png -> content/sprites_2d/animals2d/<kind>.png (1x, transparent; rows N W S E; columns
stand, walk 1-4, graze) and animals2d.json.
Usage: python build.py [--json] [--root <lpc root>]   (needs Pillow, numpy and the LPC sheets: lpc_fetch.py)"""
import argparse, json, os, sys
import numpy as np
from PIL import Image
H = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(H, '..', '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'tools', 'game_2d'))
sys.path.insert(0, H)
import lpc_sheet as L
import make_ref as R
import outfits3

LPC_JSON = os.path.join(REPO, 'content', 'sprites_2d', 'lpc2d.json')
F = 64
WALK_COLS = [0, 0, 1, 1, 2, 2, 3, 3, 4]       # LPC walk frame -> our column (stand, walk 1..4)
SLASH_COLS = [0, 0, 0, 1, 1, 1]               # LPC slash frame -> our work column
Z_BODY, Z_HEAD, Z_TOOL = 40, 130, 140


def rgba(im):
    a = np.asarray(im.convert('RGB')).astype(int)
    mag = (a[..., 0] > 180) & (a[..., 1] < 90) & (a[..., 2] > 180)
    return np.dstack([a, np.where(mag, 0, 255)]).astype(np.uint8)


def load_raw(p):
    im = Image.open(p)
    return rgba(im.resize((im.width // 4, im.height // 4), Image.NEAREST))


def lum(c): return 0.299 * c[..., 0] + 0.587 * c[..., 1] + 0.114 * c[..., 2]


def diff(base, ed):
    if ed.shape != base.shape:
        ed = np.asarray(Image.fromarray(ed).resize((base.shape[1], base.shape[0]), Image.NEAREST))
    d = (np.abs(base[..., :3].astype(int) - ed[..., :3].astype(int)).sum(-1) > 30) & (ed[..., 3] > 0)
    out = ed.copy(); out[~d] = 0
    return out


def head_mask(images, body, anim, cols):
    """Per our frame: the head layer's alpha (rows N W S E)."""
    f = L.LPC['layers']['head']['paths'][body][anim]
    w, h, px = images.get(f)
    a = np.array([p[3] for p in px], dtype=np.uint8).reshape(h, w)
    out = np.zeros((4 * F, len(cols) * F), bool)
    for c, fr in enumerate(cols):
        out[:, c * F:(c + 1) * F] = a[:4 * F, fr * F:(fr + 1) * F] > 0
    return out


def split_head(layer, hm):
    """Headwear: the item's pixels on the head or above it (down to 3 px above the chin)."""
    hat = np.zeros(layer.shape[:2], bool)
    on = layer[..., 3] > 0
    for r in range(4):
        for c in range(layer.shape[1] // F):
            ys, xs = np.nonzero(hm[r * F:(r + 1) * F, c * F:(c + 1) * F])
            if not len(ys): continue
            chin = ys.max() - 3
            sub = on[r * F:(r + 1) * F, c * F:(c + 1) * F]
            m = np.zeros_like(sub); m[:chin + 1, :] = True
            hat[r * F:(r + 1) * F, c * F:(c + 1) * F] = sub & m
    return hat


def clusters(layer, mask, kmax=4, merge=70.0):
    """Colour parts of the masked pixels: [(bool mask, mean rgb)], biggest first; dark outline pixels go with
    their nearest part."""
    rgb = layer[..., :3].astype(float)
    idx = np.argwhere(mask)
    if not len(idx): return []
    cols = rgb[mask]
    inner = lum(cols) >= L.LPC.get('outline_luma', 48)
    pts = cols[inner] if inner.any() else cols
    k = min(kmax, len(np.unique(pts, axis=0)))
    rng = np.random.default_rng(7)
    cen = pts[rng.choice(len(pts), k, replace=False)]
    for _ in range(25):
        lab = np.argmin(((pts[:, None, :] - cen[None]) ** 2).sum(-1), 1)
        cen = np.array([pts[lab == i].mean(0) if (lab == i).any() else cen[i] for i in range(k)])
    # merge close centres
    groups = list(range(k))
    for i in range(k):
        for j in range(i):
            if np.linalg.norm(cen[i] - cen[j]) < merge: groups = [groups[j] if g == groups[i] else g for g in groups]
    ug = sorted(set(groups))
    lab_all = np.argmin(((cols[:, None, :] - cen[None]) ** 2).sum(-1), 1)
    lab_all = np.array([ug.index(groups[l]) for l in lab_all])
    # outline pixels: label of the nearest inner pixel in the frame neighbourhood
    full = -np.ones(mask.shape, int)
    full[mask] = np.where(inner, lab_all, -2)
    for _ in range(4):
        todo = np.argwhere(full == -2)
        if not len(todo): break
        for y, x in todo:
            nb = full[max(0, y - 1):y + 2, max(0, x - 1):x + 2]
            v = nb[nb >= 0]
            if len(v): full[y, x] = np.bincount(v).argmax()
    full[full == -2] = 0
    out = []
    for g in range(len(ug)):
        m = full == g
        if m.sum() < 6: continue
        c = rgb[m & (lum(rgb) >= 48)]
        mean = (c.mean(0) if len(c) else rgb[m].mean(0)).round().astype(int)
        out.append((m, tuple(int(v) for v in mean)))
    out.sort(key=lambda t: -t[0].sum())
    return out


def to_lpc(walk, work):
    """Our walk (4x5) and work (4x2) frames -> LPC walk (4x9) and slash (4x6) sheets."""
    W = np.zeros((4 * F, 9 * F, 4), np.uint8); S = np.zeros((4 * F, 6 * F, 4), np.uint8)
    for i, c in enumerate(WALK_COLS): W[:, i * F:(i + 1) * F] = walk[:, c * F:(c + 1) * F]
    for i, c in enumerate(SLASH_COLS): S[:, i * F:(i + 1) * F] = work[:, c * F:(c + 1) * F]
    return W, S


def hexs(c): return '#%02x%02x%02x' % c


def build_item(lpc, images, key, mf, root, kind):
    """kind: 'outfit' | 'tool'. -> [[layer, colour, z]] or None."""
    parts = {}
    for anim, poses, cols in (('walk', R.POSES, [0, 2, 4, 6, 8]), ('slash', R.WORK, [1, 4])):
        p = os.path.join(H, 'raw', f'{key}_{"walk" if anim == "walk" else "work"}.png')
        if not os.path.exists(p): return None
        base = np.asarray(R.sheet(lpc, R.BASE['base_' + mf], scale=1, poses=poses).convert('RGBA'))
        base = rgba(Image.fromarray(base))
        lay = diff(base, load_raw(p))
        hat = split_head(lay, head_mask(images, mf, anim, cols)) if kind == 'outfit' else np.zeros(lay.shape[:2], bool)
        parts[anim] = (lay, hat)
    out = []
    for zone, z in (('body', Z_TOOL if kind == 'tool' else Z_BODY), ('head', Z_HEAD)):
        # one colour split for both anims: cluster on the walk+slash pixels together
        lw, hw = parts['walk']; ls, hs = parts['slash']
        mw = (lw[..., 3] > 0) & (hw if zone == 'head' else ~hw)
        ms = (ls[..., 3] > 0) & (hs if zone == 'head' else ~hs)
        both = np.concatenate([lw, ls], 1); mb = np.concatenate([mw, ms], 1)
        for i, (m, mean) in enumerate(clusters(both, mb)):
            lid = f'gen_{key}_{zone[0]}{i}'
            sheet = both.copy(); sheet[~m] = 0
            walk, work = sheet[:, :5 * F], sheet[:, 5 * F:]
            W, S = to_lpc(walk, work)
            d = os.path.join(root, 'gen', lid); os.makedirs(d, exist_ok=True)
            Image.fromarray(W, 'RGBA').save(os.path.join(d, 'walk.png'))
            Image.fromarray(S, 'RGBA').save(os.path.join(d, 'slash.png'))
            out.append([lid, hexs(mean), z])
    return out


def build_animal(kind, dst):
    p = os.path.join(H, 'raw', f'an_{kind}.png')
    if not os.path.exists(p): return None
    im = Image.open(p)
    cell = im.height // 4
    fr = cell // 4
    a = load_raw(p)
    Image.fromarray(a, 'RGBA').save(os.path.join(dst, f'{kind}.png'))
    # feet: the lowest opaque row in the side rows
    ys = np.nonzero(a[3 * fr:4 * fr, :, 3].any(1))[0]
    return {'file': f'animals2d/{kind}.png', 'frame': fr, 'cols': a.shape[1] // fr, 'foot': int(ys.max()) if len(ys) else fr - 2}


def build_centaur(lpc, root):
    """raw/centaur_horse.png (codex's edit of ref_centaur_m: our centaur with a new horse body) -> the horse layers
    horse_bg/fg (coat) and horsed_bg/fg (dark) in root/gen/ (N: in front of the man, else behind, as lpc_own.py)."""
    p = os.path.join(H, 'raw', 'centaur_horse.png')
    if not os.path.exists(p): return False
    FF = 96
    new = load_raw(p)
    spec = R.find(L.specs(), R.PICK['ref_centaur_m'])
    ref = rgba(R.sheet(lpc, spec, scale=1))
    pc = L.LPC['peoples']['centaur']; keep = pc.get('wear')
    pc['wear'] = []
    lpc.styled.clear()
    man = rgba(R.sheet(lpc, spec, scale=1))
    pc['wear'] = keep
    same = (np.abs(new[..., :3].astype(int) - ref[..., :3].astype(int)).sum(-1) <= 30)
    horse = (new[..., 3] > 0) & ~((man[..., 3] > 0) & same)
    rgb = new[..., :3].astype(float)
    inner = horse & (lum(rgb) >= 48)
    th = np.median(lum(rgb)[inner]) * 0.72 if inner.any() else 80
    dark = horse & (lum(rgb) < th)
    # outline pixels stay with the part they border: dark parts take their outline, the coat the rest
    out = {}
    for nm, m in (('horse', horse & ~dark), ('horsed', dark)):
        a = new.copy(); a[~m] = 0
        out[nm] = a
    walk_cols = WALK_COLS
    for nm, a in out.items():
        for lay in ('bg', 'fg'):
            W = np.zeros((4 * FF, 9 * FF, 4), np.uint8); S = np.zeros((4 * FF, 6 * FF, 4), np.uint8)
            for r in range(4):
                if (r == 0) != (lay == 'fg'): continue   # row 0 is N
                for i, c in enumerate(walk_cols): W[r * FF:(r + 1) * FF, i * FF:(i + 1) * FF] = a[r * FF:(r + 1) * FF, c * FF:(c + 1) * FF]
                for i in range(6): S[r * FF:(r + 1) * FF, i * FF:(i + 1) * FF] = a[r * FF:(r + 1) * FF, 0:FF]
            d = os.path.join(root, 'gen', f'{nm}_{lay}'); os.makedirs(d, exist_ok=True)
            Image.fromarray(W, 'RGBA').save(os.path.join(d, 'walk.png'))
            Image.fromarray(S, 'RGBA').save(os.path.join(d, 'slash.png'))
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--root')
    ap.add_argument('--json', action='store_true', help='rewrite lpc2d.json gen/layers and animals2d.json')
    a = ap.parse_args()
    images = L.Images(a.root); lpc = L.Lpc(images)
    root = images.root
    gen = {'outfits': {}, 'tools': {}}
    newl = {}
    for o in outfits3.O:
        for mf in 'mf':
            r = build_item(lpc, images, f'{o}_{mf}', mf, root, 'outfit')
            if not r: continue
            gen['outfits'].setdefault(o, {})[mf] = [[l, c] for l, c, z in r]
            for l, c, z in r: newl[l] = {'paths': {mf: {'walk': f'gen/{l}/walk.png', 'slash': f'gen/{l}/slash.png'}}, 'z': z, 'credits': ['own']}
    for t in outfits3.T:
        for mf in 'mf':
            r = build_item(lpc, images, f'tool_{t}_{mf}', mf, root, 'tool')
            if not r: continue
            gen['tools'].setdefault(t, {})[mf] = [[l, c] for l, c, z in r]
            for l, c, z in r: newl[l] = {'paths': {mf: {'walk': f'gen/{l}/walk.png', 'slash': f'gen/{l}/slash.png'}}, 'z': z, 'credits': ['own']}
    print('outfits', sum(len(v) for v in gen['outfits'].values()), 'tools', sum(len(v) for v in gen['tools'].values()), 'layers', len(newl))
    dst = os.path.join(REPO, 'content', 'sprites_2d', 'animals2d'); os.makedirs(dst, exist_ok=True)
    an = {}
    for kind in [k[3:] for k in __import__('prompts').P if k.startswith('an_')]:
        r = build_animal(kind, dst)
        if r: an[kind] = r
    print('animals', len(an))
    cen = build_centaur(lpc, root)
    print('centaur horse', cen)
    if a.json:
        txt = open(LPC_JSON, encoding='utf-8').read()
        D = json.loads(txt)
        D['layers'] = {k: v for k, v in D['layers'].items() if not k.startswith('gen_')}
        D['layers'].update(newl)
        D['gen'] = gen
        if cen:
            for k in ('horse_bg', 'horsed_bg', 'horse_fg', 'horsed_fg'):
                D['layers'][k]['paths'] = {mf: {an_: f'gen/{k}/{an_}.png' for an_ in ('walk', 'slash')} for mf in 'mf'}
        D['_doc_gen'] = ('LR-183: наряды и инструменты, нарисованные codex (tools/content_gen/char_art, build.py пишет листы в '
                         'root/gen/ и этот раздел). gen.outfits[наряд][m|f] и gen.tools[предмет][m|f]: [[слой, цвет]] вместо '
                         'outfits/tools, если лист первого слоя есть; под нарядом остаётся bare (бельё).')
        json.dump(D, open(LPC_JSON, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
        aj = os.path.join(REPO, 'content', 'sprites_2d', 'animals2d.json')
        json.dump({'_doc': 'LR-183: животные codex: rows N W S E, cols stand, walk 1-4, graze; foot: строка копыт в кадре',
                   'poses': {'stand': [0], 'walk': [1, 2, 3, 4], 'graze': [5]}, 'rows': {'N': 0, 'W': 1, 'S': 2, 'E': 3},
                   'animals': an}, open(aj, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)


if __name__ == '__main__':
    main()
