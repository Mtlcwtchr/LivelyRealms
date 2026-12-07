#!/usr/bin/env python3
"""LR-175: LPC people in our style, the reference for native/lpc2d.cpp (pixel-equal).

  python tools/game_2d/lpc_sheet.py out.png [--scale 2]   a sheet: every people x culture x slot (needs Pillow)
  python tools/game_2d/lpc_sheet.py --check                the data: layers, outfits, files in root, licences
  python tools/game_2d/lpc_sheet.py --dump dump.json       frames for lpc2d_check (native == python)

The sheets come from tools/game_2d/lpc_fetch.py (lpc2d.json root, not in git). Who wears what is
picked as in figure2d.cpp / window2d figureSpec: the people's culture, the culture's outfit of a slot.
"""
import argparse
import base64
import json
import math
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
LPC = json.load(open(os.path.join(ROOT, 'content/sprites_2d/lpc2d.json'), encoding='utf-8'))
FIG = json.load(open(os.path.join(ROOT, 'content/sprites_2d/figures2d.json'), encoding='utf-8'))


def cl(v): return max(0, min(255, math.floor(v + 0.5)))
def sh(c, f): return tuple(cl(v * f) if f < 1 else cl(v + (255 - v) * (f - 1)) for v in c)
def cool(c): return (cl(c[0] * 0.95), cl(c[1] * 0.97), cl(c[2] * 1.07))
def warm(c): return (cl(c[0] * 1.04), cl(c[1] * 1.0), cl(c[2] * 0.94))
def lum(c): return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]
def key(c): return (c[0] << 16) | (c[1] << 8) | c[2]


def hexrgb(s):
    if len(s) < 7 or s[0] != '#': return (255, 0, 255)
    try: return (int(s[1:3], 16), int(s[3:5], 16), int(s[5:7], 16))
    except ValueError: return (255, 0, 255)


def pick(lst, k):
    if not isinstance(lst, list) or not lst: return None
    return lst[k % len(lst)]


def pick_str(lst, k):
    p = pick(lst, k)
    return p if isinstance(p, str) else ''


class Images:
    """file -> (w, h, [(r, g, b, a)]) from lpc2d.json root; None: no file."""
    def __init__(self, root=None):
        self.root = root or os.path.join(ROOT, LPC.get('root', 'assets_local/lpc'))
        self.cache = {}

    def get(self, f):
        if f not in self.cache:
            p = os.path.join(self.root, f)
            if not os.path.isfile(p): self.cache[f] = None
            else:
                from PIL import Image
                im = Image.open(p).convert('RGBA')
                self.cache[f] = (im.width, im.height, list(im.get_flattened_data() if hasattr(im, "get_flattened_data") else im.getdata()))
        return self.cache[f]


def restyle(img, base, skin=None, iris=None):
    w, h, px = img
    cols = sorted({p[:3] for p in px if p[3]}, key=lambda c: (lum(c), key(c)))
    m, outline = {}, set()
    if skin is not None:
        rest = []
        for c in cols:
            if c in skin: rest.append(c); continue
            l = lum(c)
            m[c] = (244, 239, 230) if l > 200 else iris if l > 90 else sh(iris, 0.55)
        cols = rest
    T = LPC.get('tones', {})
    R = [cool(sh(base, T.get('dark', 0.5))), cool(sh(base, T.get('shade', 0.76))), base, warm(sh(base, T.get('light', 1.32)))]
    lim = LPC.get('outline_luma', 48)
    inner = [c for c in cols if lum(c) >= lim] or cols
    nt = 4 if len(inner) >= 4 else 3
    tones = R if nt == 4 else R[1:]
    n = len(inner)
    for i, c in enumerate(inner):
        m[c] = tones[min(nt - 1, i * nt // n) if n > 1 else nt - 2]
    for c in cols:
        if c not in m: outline.add(c)
    out, line = [], []
    for p in px:
        if not p[3]: out.append((0, 0, 0, 0)); line.append(0); continue
        if p[:3] in outline: out.append((0, 0, 0, p[3])); line.append(1)
        else: out.append(m[p[:3]] + (p[3],)); line.append(0)
    return (w, h, out, line)


class Lpc:
    def __init__(self, images=None):
        self.img = images or Images()
        self.styled = {}

    def colours(self, spec, P):
        C, v = {}, spec['v']
        def table(t):
            for k, c in (t or {}).items():
                if isinstance(c, list):
                    s = pick_str(c, v)
                    if s: C[k] = hexrgb(s)
                elif isinstance(c, str): C[k] = hexrgb(c)
        table(FIG.get('colours'))
        table(LPC.get('colours'))
        def from_list(lst, k, d):
            s = pick_str(lst, k)
            return hexrgb(s or d)
        C['skin'] = hexrgb(spec['skin']) if spec.get('skin') else from_list(P.get('skins'), v, '#d09a70')
        C['hair'] = hexrgb(spec['hair_colour']) if spec.get('hair_colour') else from_list(P.get('hairs'), v + 1, '#3a2418')
        C['iris'] = from_list(P.get('irises'), v, '#4a3a2a')
        if isinstance(P.get('fur'), list) and pick_str(P['fur'], v): C['fur'] = hexrgb(pick_str(P['fur'], v))   # LR-176
        co = pick(P.get('coats'), v)
        if isinstance(co, list) and len(co) >= 2 and all(isinstance(x, str) for x in co[:2]): C['coat'], C['coat_d'] = hexrgb(co[0]), hexrgb(co[1])
        table(P.get('colours'))
        O = FIG.get('outfits', {}).get(spec.get('outfit') or '')
        if O: table(O.get('colours'))
        cu = FIG.get('cultures', {}).get(spec.get('culture') or '')
        if cu: table(cu.get('colours'))
        if spec.get('dye') and O and isinstance(O.get('dye'), str) and O['dye']: C[O['dye']] = hexrgb(spec['dye'])
        return C

    @staticmethod
    def ref(r, C):
        if r.startswith('#'): return hexrgb(r)
        name, k = r, 1.0
        if '*' in r:
            name, ks = r.split('*', 1)
            k = float(ks)
        c = C.get(name) or C.get('fallback') or (230, 220, 196)
        return c if k == 1 else sh(c, k)

    def plan(self, spec):
        lp = LPC.get('peoples', {})
        if spec['people'] not in lp: return None
        P = FIG['peoples'].get(spec['people'], {})
        fem = True if P.get('sex') == 'f' else False if P.get('sex') == 'm' else spec['fem']
        mf = 'f' if fem else 'm'
        body = 'c' if spec['child'] else mf
        pp = lp[spec['people']]
        if spec['child'] and pp.get('adult_only'): return None   # LR-176: the child keeps the old figure
        C = self.colours(spec, P)
        parts, layers = [], LPC['layers']
        drop = set() if spec['child'] else set(pp.get('drop', []))
        head = '' if spec['child'] else pp.get('head', '')
        def add(l, c):
            if l == 'head' and head: l = head
            if l in drop or l not in layers or body not in layers[l]['paths']: return
            parts.append((layers[l].get('z', 50), len(parts), l, self.ref(c, C)))
        for b in LPC.get('base', []): add(b, 'skin')
        for b in lp[spec['people']].get('add', []): add(b, 'skin')
        if spec['child']:
            for h in LPC.get('child_hairs', {}).get(mf, []): add(h, 'hair')
        else:
            hair = spec.get('hair') or pick_str(P.get('hair_f' if fem else 'hair_m'), spec['v']) or ('long' if fem else 'short')
            hair = FIG.get('hair_alias', {}).get(hair, hair)
            hl = LPC['hairs'][hair] if hair in LPC['hairs'] else LPC['hairs'].get('long' if fem else 'short', [])
            for h in hl: add(h, 'hair')
            if not fem:
                beard = spec.get('beard') or pick_str(P.get('beards'), spec['v'] * 7 + 3) or 'none'
                beard = FIG.get('beard_alias', {}).get(beard, beard)
                for b in LPC.get('beards', {}).get(beard, []): add(b, 'hair')
        if spec['child']: lst = LPC.get('child_outfit', {}).get(mf, [])
        elif not spec.get('outfit'): lst = LPC.get('bare', {}).get(mf, [])
        else:
            if spec['outfit'] not in LPC.get('outfits', {}): return None
            lst = LPC['outfits'][spec['outfit']].get(mf, [])
            g = self.gen('outfits', spec['outfit'], mf)   # LR-183: codex's outfit over the underwear
            if g: lst = LPC.get('bare', {}).get(mf, []) + g
        for e in lst:   # [layer, colour] or [layer, colour, 'hide']: worn only with nudity hidden
            if len(e) < 3 or spec.get('hide'): add(e[0], e[1])
        free = set()   # LR-176: what the people always wears and the tool: the clip mask leaves them whole
        if not spec['child']:
            drop = set()
            for l, c in pp.get('wear', []): add(l, c); free.add(l)
            tl = self.gen('tools', spec.get('tool') or '', body) or LPC.get('tools', {}).get(spec.get('tool') or '', [])
            for l, c in tl:
                f = self.file_of(l, body, 'walk')
                if f and self.img.get(f) is not None: add(l, c); free.add(l)
        parts.sort(key=lambda p: (p[0], p[1]))
        return {'body': body, 'parts': parts, 'iris': C.get('iris', (74, 58, 42)), 'free': free, 'people': pp, 'child': spec['child']}

    def gen(self, kind, name, body):
        """LR-183: lpc2d.json gen[kind][name][body] when its first layer's walk sheet is there, else []."""
        g = LPC.get('gen', {}).get(kind, {}).get(name, {}).get(body) or []
        if not g: return []
        f = self.file_of(g[0][0], body, 'walk')
        return g if f and self.img.get(f) is not None else []

    def file_of(self, layer, body, anim):
        return LPC['layers'].get(layer, {}).get('paths', {}).get(body, {}).get(anim, '')

    def sheet(self, part, body, anim, iris):
        f = self.file_of(part[2], body, anim)
        if not f: return None
        img = self.img.get(f)
        if img is None: return None
        eyes = LPC['layers'][part[2]].get('eyes', False)
        sf = self.file_of('body', body, anim) if eyes else ''
        k = (f, part[3], iris if eyes else None, sf)
        if k not in self.styled:
            skin = None
            if eyes:
                b = self.img.get(sf)
                skin = {p[:3] for p in b[2] if p[3]} if b else set()
            self.styled[k] = restyle(img, part[3], skin, iris)
        return self.styled[k]

    def covers(self, spec):
        pl = self.plan(spec)
        if not pl or not pl['parts']: return False
        anim = LPC.get('poses', {}).get('stand', {}).get('anim', 'walk')
        return all(self.sheet(p, pl['body'], anim, pl['iris']) for p in pl['parts'])

    def frame(self, spec, side, pose):
        """pose: {'step': -1..3, 'work': 0|1, 'swing': 0|1} -> [(r, g, b, a)] F*F, or None."""
        if not self.covers(spec): return None
        pl = self.plan(spec)
        F = LPC.get('frame', 64)
        poses = LPC.get('poses', {})
        rows = LPC.get('rows', {})
        side_row = rows.get(side, {'N': 0, 'W': 1, 'E': 3}.get(side, 2))
        # LR-233: a named move (act + frame), else walk / work / stand; a layer without the move's sheet draws the
        # pose's standin (a still frame), else the whole figure takes its fallback move (at last: stand)
        if pose.get('act') and pose['act'] in poses: name, idx = pose['act'], pose.get('frame', 0)
        elif pose.get('step', -1) >= 0: name, idx = 'walk', pose['step']
        elif pose.get('work'): name, idx = 'work', pose.get('swing', 0)
        else: name, idx = 'stand', 0
        sheets = None
        for _ in range(6):
            ps = poses.get(name, {})
            anim = ps.get('anim', 'walk')
            frs = ps.get('frames') or [0]
            fr = frs[max(0, idx) % len(frs)]
            row = ps['row'] if isinstance(ps.get('row'), int) else side_row
            si = ps.get('standin', {})
            use = []
            for p in pl['parts']:
                s = self.sheet(p, pl['body'], anim, pl['iris'])
                f_, r_ = fr, row
                if s is None and si.get('anim'): s, f_, r_ = self.sheet(p, pl['body'], si['anim'], pl['iris']), si.get('frame', 0), side_row
                if s is None: use = None; break
                use.append((s, f_, r_))
            if use is not None: sheets = use; break
            if name == 'stand': return None
            fb = ps.get('fallback', 'stand')
            name = fb if fb in poses else 'stand'
        if not sheets: return None
        pp = {} if pl['child'] else pl['people']
        HF = F                                   # the human frame; FF: the picture (a centaur's is bigger)
        FF = pp.get('frame', F)
        at = pp.get('at', {}).get(side, [0, 0]) if FF != HF else [0, 0]
        bl = pp.get('bob', {}).get(anim, {}).get(side, [])
        bob = bl[fr] if FF != HF and fr < len(bl) else 0
        clip = None
        cf = self.file_of(pp.get('clip', ''), pl['body'], anim) if pp.get('clip') else ''
        ci = self.img.get(cf) if cf else None
        if ci is not None and fr * HF + HF <= ci[0] and row * HF + HF <= ci[1]:
            clip = [ci[2][(row * HF + y) * ci[0] + fr * HF + x][3] > 0 for y in range(HF) for x in range(HF)]
        F = FF
        out = [(0, 0, 0, 0)] * (F * F)
        line = [0] * (F * F)
        for part, ((w, h, spx, sline), pf, pr) in zip(pl['parts'], sheets):
            lf = LPC['layers'][part[2]].get('frame', HF)
            x0, y0 = pf * lf, pr * lf
            if x0 + lf > w or y0 + lf > h: continue
            ox, oy = (0, 0) if lf == F else (at[0], at[1] + bob)
            cut = clip if lf == HF and part[2] not in pl['free'] else None
            for y in range(lf):
                ty = y + oy
                if ty < 0 or ty >= F: continue
                for x in range(lf):
                    tx = x + ox
                    if tx < 0 or tx >= F: continue
                    if cut and cut[y * lf + x]: continue
                    si, di = (y0 + y) * w + x0 + x, ty * F + tx
                    p = spx[si]
                    sa = p[3]
                    if not sa: continue
                    line[di] = sline[si]
                    d = out[di]
                    da = d[3]
                    if sa == 255 or da == 0: out[di] = p; continue
                    a = sa + da * (255 - sa) / 255.0
                    mix = lambda s1, d1: cl((s1 * sa + d1 * da * (255 - sa) / 255.0) / a)
                    out[di] = (mix(p[0], d[0]), mix(p[1], d[1]), mix(p[2], d[2]), cl(a))
        k = LPC.get('outline_k', 0.36)
        before = list(out)
        NB = ((0, -1), (-1, 0), (1, 0), (0, 1), (-1, -1), (1, -1), (-1, 1), (1, 1))
        for y in range(F):
            for x in range(F):
                i = y * F + x
                if not line[i] or not before[i][3]: continue
                seen, cnt = [], []
                for dx, dy in NB:
                    qx, qy = x + dx, y + dy
                    if qx < 0 or qy < 0 or qx >= F or qy >= F: continue
                    q = qy * F + qx
                    if line[q] or not before[q][3]: continue
                    c = before[q][:3]
                    if c in seen: cnt[seen.index(c)] += 1
                    else: seen.append(c); cnt.append(1)
                c, best = (40, 28, 24), 0
                for j, s in enumerate(seen):
                    if cnt[j] > best: best, c = cnt[j], s
                out[i] = cool(sh(c, k)) + (before[i][3],)
        ks = pp.get('t', {}).get('body_sy', 1)
        if ks != 1 and F == HF:   # LR-176: the body below the neck squeezed toward the feet (dwarf, goblin)
            bf = self.file_of('body', pl['body'], anim)
            bi = self.img.get(bf) if bf else None
            ny = -1
            if bi is not None and fr * F + F <= bi[0] and row * F + F <= bi[1]:
                for y in range(F):
                    if any(bi[2][(row * F + y) * bi[0] + fr * F + x][3] for x in range(F)): ny = y + 1; break
            if ny >= 0:
                base = int(LPC.get('anchor', [32, 61])[1]) + 1
                lim = (base - ny) * ks
                sq = [(0, 0, 0, 0)] * (F * F)
                for y in range(F):
                    if y >= base: sy = y
                    else:
                        d = base - y
                        sy = math.floor(base - d / ks + 0.5) if d <= lim else math.floor(ny - (d - lim) + 0.5)
                    if 0 <= sy < F: sq[y * F:y * F + F] = out[sy * F:sy * F + F]
                out = sq
        return out

    def place(self, spec):
        """Where the picture sits: frame, the feet (ax, ay), the stretch (sx, sy), the head square (x, y, size)."""
        pp = {} if spec.get('child') else LPC.get('peoples', {}).get(spec['people'], {})
        F = LPC.get('frame', 64)
        ax, ay = LPC.get('anchor', [32, 61])
        port = list(LPC.get('portrait', [16, 8, 32]))
        t = pp.get('t', {})
        if pp.get('frame', F) != F:
            a = pp.get('at', {}).get('S', [0, 0])
            port[0] += a[0]; port[1] += a[1]
            ax, ay = pp.get('anchor', [ax, ay])
        elif t.get('body_sy', 1) != 1:
            port[1] += math.floor((ay + 1 - 33) * (1 - t['body_sy']) + 0.5)
        return {'frame': pp.get('frame', F), 'ax': ax, 'ay': ay, 'sx': t.get('sx', 1), 'sy': t.get('sy', 1), 'port': port}


def specs():
    """Everyone LPC draws: each covered people with its culture(s), each slot, both sexes, a child."""
    out = []
    cp = FIG.get('cultures_people', {})
    tools = sorted(LPC.get('tools', {}))
    for people in LPC.get('peoples', {}):
        cults = [c for c, p in cp.items() if p == people] or [FIG['peoples'].get(people, {}).get('culture', '')]
        for cul in cults:
            cu = FIG['cultures'].get(cul, {})
            for slot in ('daily', 'festive', 'war', 'rite', 'warm'):
                if slot not in cu: continue
                for fem in (False, True):
                    out.append(dict(people=people, culture=cul, slot=slot, outfit=cu[slot], fem=fem, child=False, v=len(out) % 7))
                    if len(out) % 4 == 0 and tools: out[-1]['tool'] = tools[len(out) // 4 % len(tools)]   # LR-176: some hold a tool
                    if len(out) % 6 == 1: out[-1]['hide'] = True   # some with nudity hidden
            for fem in (False, True):
                out.append(dict(people=people, culture=cul, slot='child', outfit=cu.get('daily', ''), fem=fem, child=True, v=len(out) % 7))
    return out


def check():
    bad = []
    L = LPC['layers']
    for oid, o in LPC.get('outfits', {}).items():
        if oid not in FIG.get('outfits', {}): bad.append(f'outfit {oid}: not in figures2d.json outfits')
        for mf in ('m', 'f'):
            for l, c in (e[:2] for e in o.get(mf, [])):
                if l not in L: bad.append(f'outfit {oid}/{mf}: no layer {l}')
                elif mf not in L[l]['paths']: bad.append(f'outfit {oid}/{mf}: layer {l} has no {mf} body')
    for p in LPC.get('peoples', {}):
        if p not in FIG.get('peoples', {}): bad.append(f'people {p}: not in figures2d.json')
        for cul, pp in FIG.get('cultures_people', {}).items():
            if pp != p: continue
            for slot, o in FIG['cultures'].get(cul, {}).items():
                if isinstance(o, str) and o not in LPC.get('outfits', {}): bad.append(f'{p}/{cul}/{slot}: outfit {o} not in lpc2d.json')
    for p, pp in LPC.get('peoples', {}).items():   # LR-176
        for l in [pp.get('head'), pp.get('clip')] + list(pp.get('drop', [])) + [w[0] for w in pp.get('wear', [])]:
            if l and l not in L: bad.append(f'people {p}: no layer {l}')
        if pp.get('frame', LPC.get('frame', 64)) != LPC.get('frame', 64) and ('at' not in pp or 'anchor' not in pp): bad.append(f'people {p}: a big frame needs at and anchor')
    for t, ls in LPC.get('tools', {}).items():
        if t not in FIG.get('tools', {}): bad.append(f'tool {t}: not in figures2d.json tools')
        for l, c in ls:
            if l not in L: bad.append(f'tool {t}: no layer {l}')
    for tbl in ('hairs', 'beards'):
        for k, ls in LPC.get(tbl, {}).items():
            for l in ls:
                if l not in L: bad.append(f'{tbl}.{k}: no layer {l}')
    for h in FIG.get('hairs', {}):
        if h not in LPC.get('hairs', {}): bad.append(f'hair style {h} of figures2d.json has no LPC layers')
    for b in FIG.get('beards', {}):
        if b not in LPC.get('beards', {}): bad.append(f'beard {b} of figures2d.json has no LPC layers')
    CR = LPC.get('credits', {})
    for lid, l in L.items():
        if 'walk' not in json.dumps(l['paths']): bad.append(f'layer {lid}: no walk sheet')
        for c in l.get('credits', []):
            if c not in CR: bad.append(f'layer {lid}: credit {c} missing')
            elif not re.search(r'CC0|OGA-BY|^CC-BY \d', CR[c].get('license', '')) or 'SA' in CR[c].get('license', ''):
                bad.append(f'layer {lid}: credit {c} licence {CR[c].get("license")} is share-alike')
        if not l.get('credits'): bad.append(f'layer {lid}: no credits')
    return bad


def missing_files(images):
    return sorted({f for l in LPC['layers'].values() for b in l['paths'].values() for a, f in b.items() if a == 'walk' and images.get(f) is None})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out', nargs='?')
    ap.add_argument('--scale', type=int, default=2)
    ap.add_argument('--check', action='store_true')
    ap.add_argument('--dump')
    ap.add_argument('--root')
    a = ap.parse_args()
    bad = check()
    if a.check:
        imgs = Images(a.root)
        try:
            miss = missing_files(imgs)
        except ImportError:
            miss = []
            print('Pillow is not installed: sheets not read')
        for b in bad: print('BAD', b)
        if miss: print(f'{len(miss)} walk sheets not in {imgs.root} (python tools/game_2d/lpc_fetch.py)')
        print('lpc2d.json:', 'ok' if not bad else f'{len(bad)} problems')
        return 1 if bad else 0
    lpc = Lpc(Images(a.root))
    S = specs()
    if a.dump:
        out = []
        poses = [{'step': -1}, {'step': 1}, {'step': -1, 'work': 1, 'swing': 1},   # LR-233: + the moves of fights
                 {'act': 'thrust', 'frame': 5}, {'act': 'shoot', 'frame': 9}, {'act': 'cast', 'frame': 3}, {'act': 'hurt', 'frame': 1},
                 {'act': 'fall', 'frame': 5}, {'act': 'slash', 'frame': 3}]
        for i, s in enumerate(S):
            if i % 3: continue
            for side in 'NWSE':
                pose = poses[(i // 3 * 3 + 'NWSE'.index(side)) % len(poses)]
                px = lpc.frame(s, side, pose)
                if px is None: continue
                raw = bytes(v for p in px for v in p)
                out.append({'spec': s, 'side': side, 'pose': pose, 'rgba': base64.b64encode(raw).decode()})
        json.dump(out, open(a.dump, 'w'))
        print('dumped', len(out), 'frames')
        return 0
    if not a.out: ap.print_help(); return 2
    from PIL import Image, ImageDraw
    F = 100
    cols = [('S', {'step': -1}), ('S', {'step': 1}), ('E', {'step': 2}), ('W', {'step': -1, 'work': 1, 'swing': 1}), ('N', {'step': -1})]
    rows = [S[i:i + 2] for i in range(0, len(S), 2)]
    W = 150 + len(cols) * 2 * F
    sheet = Image.new('RGBA', (W, len(rows) * F), (205, 191, 155, 255))
    dr = ImageDraw.Draw(sheet)
    for r, pair in enumerate(rows):
        s0 = pair[0]
        dr.text((4, r * F + 24), f"{s0['people']} {s0['culture']}\n{s0['slot']} {s0['outfit']}", fill=(36, 31, 25, 255))
        for j, s in enumerate(pair):
            pc = lpc.place(s)
            for c, (side, pose) in enumerate(cols):
                px = lpc.frame(s, side, pose)
                if px is None: continue
                im = Image.new('RGBA', (pc['frame'], pc['frame']))
                im.putdata(px)
                im = im.resize((max(1, round(im.width * pc['sx'])), max(1, round(im.height * pc['sy']))), Image.NEAREST)
                x = 150 + (j * len(cols) + c) * F + F // 2 - round(pc['ax'] * pc['sx']); y = r * F + F - 6 - round(pc['ay'] * pc['sy'])
                sheet.alpha_composite(im, (max(0, x), max(0, y)))
    sheet = sheet.resize((sheet.width * a.scale, sheet.height * a.scale), Image.NEAREST)
    sheet.save(a.out)
    print(a.out, len(S), 'figures;', 'data ok' if not bad else f'{len(bad)} data problems (--check)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
