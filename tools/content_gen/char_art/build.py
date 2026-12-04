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
import retool
import lpc_own as O

LPC_JSON = os.path.join(REPO, 'content', 'sprites_2d', 'lpc2d.json')
F = 64
WALK_COLS = [0, 0, 1, 1, 2, 2, 3, 3, 4]       # LPC walk frame -> our column (stand, walk 1..4)
SLASH_COLS = [0, 0, 0, 1, 1, 1]               # LPC slash frame -> our work column
Z_BODY, Z_HEAD, Z_TOOL = 40, 130, 140
Z_TOOL_BACK = 4                                 # an item in the far hand: behind the body (10)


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


_HANDS = {}


def hands(root, mf):
    """Our hand in each LPC walk / slash frame (lpc_own.hands, from the LPC bracers)."""
    if mf not in _HANDS:
        O.SS = root.rstrip('/\\') + '/'
        _HANDS[mf] = {a: O.hands(mf, a) for a in ('walk', 'slash')}
        _HANDS[mf]['slash'] = O.work_hands(O.load(O.L2['body']['paths'][mf]['slash']), _HANDS[mf]['slash'])
    return _HANDS[mf]


def build_item(lpc, images, key, mf, root, kind):
    """kind: 'outfit' | 'tool'. -> [[layer, colour, z]] or None."""
    parts = {}
    for anim, poses, cols in (('walk', R.POSES, [0, 2, 4, 6, 8]), ('slash', R.WORK, [1, 4])):
        p = os.path.join(H, 'raw', f'{key}_{"walk" if anim == "walk" else "work"}.png')
        if not os.path.exists(p): return None
        base = np.asarray(R.sheet(lpc, R.BASE['base_' + mf], scale=1, poses=poses).convert('RGBA'))
        base = rgba(Image.fromarray(base))
        lay = diff(base, load_raw(p))
        hm = head_mask(images, mf, anim, cols)
        hat = split_head(lay, hm) if kind == 'outfit' else np.zeros(lay.shape[:2], bool)
        if kind == 'tool':   # the arm codex moved to grip the item: a skin layer, not the item's colours
            sk = base[hm & (base[..., 3] > 0)][:, :3].astype(int)
            sk = np.unique(sk[lum(sk.astype(float)) >= 70], axis=0)
            on = lay[..., 3] > 0
            px = lay[on][:, :3].astype(int)
            near = np.zeros(len(px), bool)
            for c in sk: near |= np.abs(px - c).sum(1) < 36
            skin = np.zeros(on.shape, bool); skin[on] = near
            parts[anim] = (lay, hat, skin)
        else:
            parts[anim] = (lay, hat, np.zeros(lay.shape[:2], bool))
    out = []
    if kind == 'tool':   # LR-183: the item re-seated in our hand in every frame (retool.py)
        lw, _, kw = parts['walk']; ls, _, ks = parts['slash']
        fr = np.concatenate([lw, ls], 1).copy(); fr[np.concatenate([kw, ks], 1)] = 0
        W, S = retool.retool(fr, key.split('_')[1], hands(root, mf))
        both = np.concatenate([W, S], 1)
        far = retool.far_mask(hands(root, mf))          # in the far hand: behind the body (a second layer)
        for i, (m, mean) in enumerate(clusters(both, both[..., 3] > 0)):
            for tag, zz, mm in (('b', Z_TOOL, m & ~far), ('k', Z_TOOL_BACK, m & far)):
                if not mm.any() and tag == 'k': continue
                lid = f'gen_{key}_{tag}{i}'
                sheet = both.copy(); sheet[~mm] = 0
                d = os.path.join(root, 'gen', lid); os.makedirs(d, exist_ok=True)
                Image.fromarray(sheet[:, :9 * F], 'RGBA').save(os.path.join(d, 'walk.png'))
                Image.fromarray(sheet[:, 9 * F:], 'RGBA').save(os.path.join(d, 'slash.png'))
                out.append([lid, hexs(mean), zz])
        return out
    for zone, z in (('body', Z_TOOL if kind == 'tool' else Z_BODY), ('head', Z_HEAD)):
        # one colour split for both anims: cluster on the walk+slash pixels together
        lw, hw, kw = parts['walk']; ls, hs, ks = parts['slash']
        mw = (lw[..., 3] > 0) & (hw if zone == 'head' else ~hw) & ~kw
        ms = (ls[..., 3] > 0) & (hs if zone == 'head' else ~hs) & ~ks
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


# The sim's kinds (content/ai/species.json) -> the sheet that draws them
ALIAS = {'ox': 'cattle', 'hens': 'chicken', 'goats': 'goat', 'pony': 'horse', 'mule': 'donkey', 'war_wolf': 'wolf'}
# Until codex draws an_<kind>: earlier sheets, some recoloured (coat -> rgb, dark parts darkened by k)
FALLBACK = {'wild_horse': ('horse_walk.png', None),
            'horse': ('horse_walk.png', ((112, 64, 36), 0.45)), 'aurochs': ('an_cattle.png', ((58, 40, 30), 0.6))}


def recolour(a, coat, k):
    """The coat (above the median light) to `coat`, keeping the tone ranks; dark parts darker by k."""
    rgb = a[..., :3].astype(float); on = a[..., 3] > 0
    l = lum(rgb); med = np.median(l[on]) if on.any() else 128
    out = a.copy()
    light = on & (l >= med * 0.72)
    f = (l / max(med, 1))[..., None]
    out[..., :3][light] = np.clip(np.array(coat)[None, :] * f[light], 0, 255).astype(np.uint8)
    darkm = on & ~light
    out[..., :3][darkm] = np.clip(rgb[darkm] * k, 0, 255).astype(np.uint8)
    return out


# LPC style farm animals by Daniel Eddeland (daneeklu), CC-BY 3.0 / GPL2: oga/farm/LICENSE.txt. Same LPC scale as
# our people, rows N W S E, 4 walk frames, 4 eat frames. Recoloured to our ramps (ancient breeds, not modern ones):
# kind -> (sheet, coat ramp dark..light, keep saturated reds: comb, feet, udder)
FARM = {'sheep': ('sheep', [(70, 58, 44), (150, 132, 104), (198, 182, 150), (226, 214, 186)], False),
        'pig': ('pig', [(34, 26, 22), (74, 56, 44), (110, 84, 62), (140, 110, 82)], False),
        'chicken': ('chicken', [(60, 28, 16), (128, 62, 28), (176, 98, 44), (214, 150, 80)], True)}


def farm_animal(kind, dst):
    """stand = walk 0, walk 1-4, graze = eat 3; each coat tone rank -> our ramp, the edge -> a darkened ramp outline."""
    name, ramp, keep = FARM[kind]
    d = os.path.join(H, 'oga', 'farm')
    w, e = (np.array(Image.open(os.path.join(d, f'{name}_{k}.png')).convert('RGBA')) for k in ('walk', 'eat'))
    fr = w.shape[0] // 4
    out = np.zeros((4 * fr, 6 * fr, 4), np.uint8)
    for i, (src, c) in enumerate(((w, 0), (w, 0), (w, 1), (w, 2), (w, 3), (e, 3))):
        out[:, i * fr:(i + 1) * fr] = src[:, c * fr:(c + 1) * fr]
    if fr > 96:   # the client's big atlas holds up to 96 px frames: crop to the union of the frames' boxes
        cells = out.reshape(4, fr, 6, fr, 4)[..., 3].any(axis=(0, 2))
        ys, xs = np.nonzero(cells)
        assert ys.max() - ys.min() < 96 and xs.max() - xs.min() < 96, kind
        y0 = min(max(0, ys.max() + 2 - 96), fr - 96); x0 = min(max(0, (xs.min() + xs.max() - 95) // 2), fr - 96)
        out = out.reshape(4, fr, 6, fr, 4)[:, y0:y0 + 96, :, x0:x0 + 96].reshape(4 * 96, 6 * 96, 4)
        fr = 96
    rgb = out[..., :3].astype(int); on = out[..., 3] > 0
    red = (rgb[..., 0] - np.maximum(rgb[..., 1], rgb[..., 2]) > 50) if keep else np.zeros_like(on)
    pad = np.pad(on, 1)
    edge = on & ~(pad[:-2, 1:-1] & pad[2:, 1:-1] & pad[1:-1, :-2] & pad[1:-1, 2:])
    l = lum(rgb.astype(float))
    coat = on & ~red & ~edge & (l >= 40)
    qs = np.quantile(l[coat], [0.15, 0.45, 0.8]) if coat.any() else [64, 128, 192]
    rank = np.digitize(l, qs)
    R = np.array(ramp, np.uint8)
    res = out.copy()
    res[coat, :3] = R[rank[coat]]
    ol = on & ~red & ~coat
    res[ol, :3] = (np.array(ramp[0]) * 0.55).astype(np.uint8)
    res[on, 3] = 255
    Image.fromarray(res, 'RGBA').save(os.path.join(dst, f'{kind}.png'))
    ys = np.nonzero(res[3 * fr:4 * fr, :, 3].any(1))[0]
    return {'file': f'animals2d/{kind}.png', 'frame': fr, 'cols': 6, 'foot': int(ys.max()),
            'credits': 'Daniel Eddeland (daneeklu), LPC style farm animals, CC-BY 3.0, https://opengameart.org/content/lpc-style-farm-animals'}


# the standing animal's height in px (side view) where codex's is off next to a ~50 px human (the user's sheet check, 03.12)
SIZE = {'bear': 44, 'shepherd_dog': 28, 'fox': 23, 'goose': 22, 'lynx': 27, 'yak': 44, 'cat': 18, 'wolf': 34}


def fit96(a, fr, cols):
    """Frames over 96 px (the client's big atlas) are cropped to the union of the frames' boxes."""
    if fr <= 96: return a, fr
    cells = a.reshape(4, fr, cols, fr, 4)[..., 3].any(axis=(0, 2))
    ys, xs = np.nonzero(cells)
    assert ys.max() - ys.min() < 96 and xs.max() - xs.min() < 96
    y0 = min(max(0, ys.max() + 2 - 96), fr - 96); x0 = min(max(0, (xs.min() + xs.max() - 95) // 2), fr - 96)
    return a.reshape(4, fr, cols, fr, 4)[:, y0:y0 + 96, :, x0:x0 + 96].reshape(4 * 96, cols * 96, 4), 96


def build_animal(kind, dst):
    if kind in FARM and os.path.exists(os.path.join(H, 'oga', 'farm', f'{FARM[kind][0]}_walk.png')):
        return farm_animal(kind, dst)
    p = os.path.join(H, 'raw', f'an_{kind}.png')
    tint = None
    if not os.path.exists(p) and kind in FALLBACK:
        p, tint = os.path.join(H, 'raw', FALLBACK[kind][0]), FALLBACK[kind][1]
    if not os.path.exists(p): return None
    im = Image.open(p)
    cell = im.height // 4
    fr = cell // 4
    a = load_raw(p)
    if kind in SIZE:   # codex drew it too small or too big next to our people: redo the 1/4 with another factor
        e = a[3 * fr:4 * fr, :fr, 3] > 0
        ys = np.nonzero(e.any(1))[0]
        k = SIZE[kind] / (ys.max() - ys.min() + 1)
        F2 = int(round(fr * k))
        big = rgba(im)
        cols = im.width // cell
        a = np.zeros((4 * F2, cols * F2, 4), np.uint8)
        for r in range(4):
            for c in range(cols):
                t = Image.fromarray(big[r * cell:(r + 1) * cell, c * cell:(c + 1) * cell], 'RGBA').resize((F2, F2), Image.NEAREST)
                a[r * F2:(r + 1) * F2, c * F2:(c + 1) * F2] = np.asarray(t)
        fr = F2
        a, fr = fit96(a, fr, cols)
    if tint: a = recolour(a, *tint)
    Image.fromarray(a, 'RGBA').save(os.path.join(dst, f'{kind}.png'))
    # feet: the lowest opaque row in the side rows
    ys = np.nonzero(a[3 * fr:4 * fr, :, 3].any(1))[0]
    return {'file': f'animals2d/{kind}.png', 'frame': fr, 'cols': a.shape[1] // fr, 'foot': int(ys.max()) if len(ys) else fr - 2}


def biggest(m):
    """The largest 8-connected part of the mask."""
    lab = np.zeros(m.shape, int); best, bn, n = 0, 0, 0
    for y0, x0 in np.argwhere(m):
        if lab[y0, x0]: continue
        n += 1; st = [(y0, x0)]; lab[y0, x0] = n; cnt = 0
        while st:
            y, x = st.pop(); cnt += 1
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    q, r = y + dy, x + dx
                    if 0 <= q < m.shape[0] and 0 <= r < m.shape[1] and m[q, r] and not lab[q, r]:
                        lab[q, r] = n; st.append((q, r))
        if cnt > bn: best, bn = n, cnt
    return lab == best


def build_centaur(lpc, root):
    """The centaur's horse from codex's horse (raw/horse_walk.png: rows N W S E, stand + walk 1-4, 96x96): its head
    and neck are cut away and the body moved under our man's hips (as lpc2d.json places him). -> horse_bg/fg
    (coat) and horsed_bg/fg (dark parts) in root/gen/ (N: in front of the man, else behind, as lpc_own.py)."""
    p = os.path.join(H, 'raw', 'horse_walk.png')
    if not os.path.exists(p): return False
    FF = 96
    hs = load_raw(p)
    spec = R.find(L.specs(), R.PICK['ref_centaur_m'])
    pc = L.LPC['peoples']['centaur']; keep = pc.get('wear')
    pc['wear'] = []
    lpc.styled.clear()
    man = rgba(R.sheet(lpc, spec, scale=1))
    pc['wear'] = keep
    lpc.styled.clear()
    body = np.zeros_like(hs)
    for r, side in enumerate('NWSE'):
        st = hs[r * FF:(r + 1) * FF, :FF, 3] > 0
        mm = man[r * FF:(r + 1) * FF, :FF, 3] > 0
        mys, mxs = np.nonzero(mm)
        hip_y, man_x0, man_x1 = mys.max(), mxs.min(), mxs.max()
        wid = st.sum(1)
        if side in 'NS':
            top = int(np.argmax(wid >= 0.7 * wid.max()))          # the shoulders / the rump: the body's top
            cx = int(np.nonzero(st[top])[0].mean())
            dx, dy = (man_x0 + man_x1) // 2 - cx, hip_y - 7 - top
            cut = lambda y, x: y < top + 2
        else:
            cols = np.nonzero(st.any(0))[0]
            topy = np.array([np.argmax(st[:, x]) if st[:, x].any() else FF for x in range(FF)])
            mid = cols[len(cols) // 3: 2 * len(cols) // 3]
            back = int(np.median(topy[mid]))
            front = 1 if side == 'E' else -1
            xs = mid[::front] if front > 0 else mid[::-1]
            wx = int(mid[-1] if front > 0 else mid[0])
            for x in (range(int(mid[len(mid) // 2]), FF) if front > 0 else range(int(mid[len(mid) // 2]), -1, -1)):
                if topy[x] < back - 3: wx = x; break
            # the man's front on the horse's breast: the body under him, nothing sticking out ahead
            band = st.copy(); band[:back, :] = False; band[back + 10:, :] = False
            for y, x in np.argwhere(band):
                if front * (x - wx) >= -1 and y < back: band[y, x] = False
            bx = np.nonzero(band.any(0))[0]
            chest = int(bx.max() if front > 0 else bx.min())
            # the man's torso stands over the front legs (the user, 03.12): the front leg pair's middle under his hips
            fy = int(np.nonzero(st.any(1))[0].max())
            low = st[fy - 10:fy + 1, :]   # the legs only, under the belly
            lx = np.nonzero(low.any(0))[0]
            runs = np.split(lx, np.nonzero(np.diff(lx) > 1)[0] + 1)
            leg = runs[-1] if front > 0 else runs[0]
            if len(runs) > 1 and len(leg) < 3: leg = runs[-2] if front > 0 else runs[1]
            hip = mm[max(0, hip_y - 8):hip_y + 1]
            hx = np.nonzero(hip.any(0))[0]
            man_cx = (hx.min() + hx.max()) / 2
            dx, dy = int(round(man_cx - leg.mean())), hip_y - 4 - back
            leg_y = back + 16
            cut = (lambda wx, front, back: lambda y, x: front * (x - wx) >= -1 and y < back)(wx, front, back)
        for c in range(5):
            fr = hs[r * FF:(r + 1) * FF, c * FF:(c + 1) * FF].copy()
            for y, x in np.argwhere(fr[..., 3] > 0):
                if cut(y, x): fr[y, x] = 0
            if side in 'EW':   # the head, cut off from the body with its neck, goes too
                fr[~biggest(fr[..., 3] > 0)] = 0
            sh = np.zeros_like(fr)
            ys, xs = np.nonzero(fr[..., 3] > 0)
            ty, tx = ys + dy, xs + dx
            ok = (ty >= 0) & (ty < FF) & (tx >= 0) & (tx < FF)
            sh[ty[ok], tx[ok]] = fr[ys[ok], xs[ok]]
            if side in 'EW':   # the breast slopes forward from the man's belly, nothing boxy ahead of him
                mf_ = hx.max() if front > 0 else hx.min()
                for y, x in np.argwhere(sh[..., 3] > 0):
                    if front * (x - mf_) > max(0, y - hip_y + 2) * 0.7: sh[y, x] = 0
                sh[~biggest(sh[..., 3] > 0)] = 0
            body[r * FF:(r + 1) * FF, c * FF:(c + 1) * FF] = sh
    rgb = body[..., :3].astype(float); on = body[..., 3] > 0
    inner = on & (lum(rgb) >= 48)
    th = np.median(lum(rgb)[inner]) * 0.55 if inner.any() else 60
    dark = on & (lum(rgb) < th)
    for nm, m in (('horse', on & ~dark), ('horsed', dark)):
        a = body.copy(); a[~m] = 0
        for lay in ('bg', 'fg'):
            W = np.zeros((4 * FF, 9 * FF, 4), np.uint8); S = np.zeros((4 * FF, 6 * FF, 4), np.uint8)
            for r in range(4):
                if (r == 0) != (lay == 'fg'): continue   # row 0 is N
                for i, c in enumerate(WALK_COLS): W[r * FF:(r + 1) * FF, i * FF:(i + 1) * FF] = a[r * FF:(r + 1) * FF, c * FF:(c + 1) * FF]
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
            for p_ in ('centaur', 'steppe_centaur'):   # the walk bob is in codex's horse now
                if p_ in D['peoples'] and 'bob' in D['peoples'][p_]:
                    D['peoples'][p_]['bob'] = {an_: {sd: [0] * len(v) for sd, v in b_.items()} for an_, b_ in D['peoples'][p_]['bob'].items()}
        D['_doc_gen'] = ('LR-183: наряды и инструменты, нарисованные codex (tools/content_gen/char_art, build.py пишет листы в '
                         'root/gen/ и этот раздел). gen.outfits[наряд][m|f] и gen.tools[предмет][m|f]: [[слой, цвет]] вместо '
                         'outfits/tools, если лист первого слоя есть; под нарядом остаётся bare (бельё).')
        json.dump(D, open(LPC_JSON, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
        aj = os.path.join(REPO, 'content', 'sprites_2d', 'animals2d.json')
        json.dump({'_doc': 'LR-183: животные (codex; sheep/pig/chicken из LPC farm animals, см. CREDITS_ANIMALS.md): rows N W S E, cols stand, walk 1-4, graze; foot: строка копыт в кадре',
                   'poses': {'stand': [0], 'walk': [1, 2, 3, 4], 'graze': [5]}, 'rows': {'N': 0, 'W': 1, 'S': 2, 'E': 3},
                   'alias': {k: v for k, v in ALIAS.items() if v in an and k not in an},
                   'animals': an}, open(aj, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
        cr = sorted(k for k, v in an.items() if v.get('credits'))
        with open(os.path.join(REPO, 'CREDITS_ANIMALS.md'), 'w', encoding='utf-8') as f:
            f.write('# 2D animal art (LR-183)\n\nWritten by `python tools/content_gen/char_art/build.py --json`. Animals not listed '
                    'are our own (drawn with codex).\n\n')
            for k in cr: f.write(f'- **{k}**: {an[k]["credits"]}. Recoloured by us.\n')


if __name__ == '__main__':
    main()
