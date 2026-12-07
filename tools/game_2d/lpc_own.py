#!/usr/bin/env python3
"""LR-176: draw our own LPC-template layers (lpc2d.json paths own/...) into lpc2d.json root.

  python tools/game_2d/lpc_own.py            every own sheet (needs the LPC sheets: lpc_fetch.py)
  python tools/game_2d/lpc_own.py --root DIR another root

Needs Pillow and numpy. Not in git (LFS is spent): the sheets are generated, like lpc_fetch.py
downloads the LPC ones. What is drawn: heads of the orc, goblin and troll re-skinned to the body's
palette (so the restyle recolours them), the cyclops eye, the bull head and horns, goat legs and
hooves, the horse body of a centaur (96x96 frames), clothes cut from LPC layers with our own detail
(peplos, exomis, wrap, kaftan, shenti, usekh, sarafan, wreath, fur cap, nemes, bashlyk) and the 20
tools in the hand. A sheet is an index picture in greys: black line and 3-4 tones, which
native/lpc2d.cpp recolours as any LPC layer.
"""
import argparse
import json
import math
import os
import sys

import numpy as np
from PIL import Image

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
DATA = os.path.join(ROOT, 'content/sprites_2d/lpc2d.json')
L2 = json.load(open(DATA, encoding='utf-8'))['layers']

SS = ''   # lpc2d.json root + '/', set in main
F = 64
ANIMS = {'walk': 9, 'slash': 6, 'thrust': 8, 'spellcast': 7, 'shoot': 13, 'hurt': 6}   # LR-233: + thrust, spellcast, shoot, hurt
DIRS = ['N', 'W', 'S', 'E']
ROWS = {'hurt': ['S']}   # LR-233: LPC's hurt sheet has one row (seen from the south)
G = {1: (20, 16, 18), 2: (88, 88, 88), 3: (128, 128, 128), 4: (172, 172, 172), 5: (220, 220, 220)}
def lum(c): return .299*c[0] + .587*c[1] + .114*c[2]
def load(p):
    return np.array(Image.open(SS + p).convert('RGBA'))
def canon(a, skinset=None):
    """RGBA sheet -> index map 0 none 1 outline 2..5 tones (rank like restyle)."""
    h, w, _ = a.shape
    flat = a.reshape(-1, 4)
    op = flat[:, 3] > 0
    cols = sorted({tuple(int(v) for v in c[:3]) for c in flat[op]}, key=lambda c: (lum(c), (c[0] << 16) | (c[1] << 8) | c[2]))
    inner = [c for c in cols if lum(c) >= 48] or cols
    n = len(inner); m = {}
    for i, c in enumerate(inner):
        m[c] = 2 + (min(3, i * 4 // n) if n >= 4 else 1 + (min(2, i * 3 // n) if n > 1 else 1))
    out = np.zeros((h, w), np.uint8)
    key = (a[..., 0].astype(np.int32) << 16) | (a[..., 1].astype(np.int32) << 8) | a[..., 2]
    for c in cols:
        k = (c[0] << 16) | (c[1] << 8) | c[2]
        out[(key == k) & (a[..., 3] > 0)] = m.get(c, 1)
    return out
def torgba(ix, pal=G):
    h, w = ix.shape
    o = np.zeros((h, w, 4), np.uint8)
    for k, c in pal.items():
        o[ix == k] = c + (255,)
    return o
def save(ix, name, anim):
    p = SS + 'own/' + name + '/' + anim + '.png'
    os.makedirs(os.path.dirname(p), exist_ok=True)
    Image.fromarray(torgba(ix) if ix.ndim == 2 else ix).save(p)
def frames(anim):
    for r, d in enumerate(ROWS.get(anim, DIRS)):
        for f in range(ANIMS[anim]):
            yield d, r, f, (slice(r*F, r*F+F), slice(f*F, f*F+F))
def bbox(m):
    ys, xs = np.nonzero(m)
    if not len(ys): return None
    return xs.min(), ys.min(), xs.max(), ys.max()
def dil(m, n=1, diag=False):
    for _ in range(n):
        o = m.copy()
        o[1:] |= m[:-1]; o[:-1] |= m[1:]; o[:, 1:] |= m[:, :-1]; o[:, :-1] |= m[:, 1:]
        if diag:
            o[1:, 1:] |= m[:-1, :-1]; o[:-1, :-1] |= m[1:, 1:]; o[1:, :-1] |= m[:-1, 1:]; o[:-1, 1:] |= m[1:, :-1]
        m = o
    return m
def ero(m, n=1): return ~dil(~m, n)
def outline(ix):
    """mark boundary pixels of the mask as outline (1) where they touch transparent."""
    m = ix > 0
    edge = m & dil(~m)
    o = ix.copy(); o[edge] = 1
    return o
def label(m):
    lab = np.zeros(m.shape, np.int32); n = 0
    H, W = m.shape
    for y, x in zip(*np.nonzero(m)):
        if lab[y, x]: continue
        n += 1; st = [(y, x)]; lab[y, x] = n
        while st:
            cy, cx = st.pop()
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    qy, qx = cy + dy, cx + dx
                    if 0 <= qy < H and 0 <= qx < W and m[qy, qx] and not lab[qy, qx]: lab[qy, qx] = n; st.append((qy, qx))
    return lab, n

# ---- tiny shape renderer: shapes -> index map (1 outline, 2..5 tones)
def ell(cx, cy, rx, ry, **k): return dict(t='e', cx=cx, cy=cy, rx=rx, ry=ry, **k)
def cap(x0, y0, x1, y1, r0, r1=None, **k): return dict(t='c', x0=x0, y0=y0, x1=x1, y1=y1, r0=r0, r1=r0 if r1 is None else r1, **k)
def _inside(s, X, Y):
    """-> (inside mask, shading value -1..1: + lit)"""
    if s['t'] == 'e':
        u = (X - s['cx']) / s['rx']; v = (Y - s['cy']) / s['ry']
        return u*u + v*v <= 1, -(u*0.45 + v*0.8)
    dx, dy = s['x1'] - s['x0'], s['y1'] - s['y0']
    L2 = dx*dx + dy*dy or 1e-6
    t = ((X - s['x0'])*dx + (Y - s['y0'])*dy) / L2
    t = np.clip(t, 0, 1)
    px, py = s['x0'] + t*dx, s['y0'] + t*dy
    r = s['r0'] + (s['r1'] - s['r0']) * t
    ddx, ddy = X - px, Y - py
    return ddx*ddx + ddy*ddy <= r*r, -(ddx*0.45 + ddy*0.8) / np.maximum(r, .5)
def draw(shapes, size=F, edges=True):
    """shapes in back-to-front order; opts: tone (fixed index), bias (shift of shading), g (group id: outline drawn between groups), flat"""
    Y, X = np.mgrid[0:size, 0:size].astype(np.float32) + 0.5
    ix = np.zeros((size, size), np.uint8); grp = np.zeros((size, size), np.int16)
    for n, s in enumerate(shapes):
        m, v = _inside(s, X, Y)
        if s.get('clip') is not None: m &= s['clip'](X, Y)
        if 'tone' in s: tone = np.full(m.shape, s['tone'], np.uint8)
        else:
            v = v + s.get('bias', 0)
            hi, lo = s.get('hi', .45), s.get('lo', -.35)
            tone = np.where(v > hi, 5, np.where(v < lo, 3, 4)).astype(np.uint8)
            if s.get('deep'): tone = np.where(v < s['deep'], 2, tone)
        ix[m] = tone[m]; grp[m] = s.get('g', 1)
    if edges:
        m = ix > 0
        e = m & dil(~m)
        # between groups: the lower-priority (smaller g) side gets the line
        for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
            sh = np.roll(grp, (dy, dx), (0, 1))
            e |= m & (sh > grp) & (sh > 0)
        ix[e] = 1
    return ix
def stamp(dst, src, dx=0, dy=0, over=True):
    """paste index map src shifted into dst (same size)"""
    H, W = dst.shape
    ys, xs = np.nonzero(src)
    for y, x in zip(ys, xs):
        yy, xx = y + dy, x + dx
        if 0 <= yy < H and 0 <= xx < W and (over or dst[yy, xx] == 0): dst[yy, xx] = src[y, x]
def mirror(ix, cx2):
    """mirror around x = cx2/2 (cx2 = x0 + x1 of the pair)"""
    o = np.zeros_like(ix)
    ys, xs = np.nonzero(ix)
    for y, x in zip(ys, xs):
        xx = cx2 - x
        if 0 <= xx < ix.shape[1]: o[y, xx] = ix[y, x]
    return o
SKP = {1: (39,25,32), 2: (204,134,101), 3: (228,164,124), 4: (249,213,186), 5: (250,236,231)}


def gen_heads():
    SK = [(153,66,60),(204,134,101),(228,164,124),(249,213,186),(250,236,231)]
    OUT = (39,25,32)
    def reskin(src, name):
        for anim in ANIMS:
            a = load(src + '/' + anim + '.png').copy()
            rgb = a[..., :3].astype(int); op = a[..., 3] > 0
            r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
            L = .299*r + .587*g + .114*b
            green = op & (g > r*1.25) & (g > b*1.25)
            cols = sorted({tuple(c) for c in rgb[green]}, key=lum)
            for i, c in enumerate(cols):
                a[green & (r == c[0]) & (g == c[1]) & (b == c[2]), :3] = SK[min(4, i * 5 // len(cols))] if len(cols) != 5 else SK[i]
            dark = op & ~green & (L < 34)
            a[dark, :3] = OUT
            rest = op & ~green & ~dark
            sat = rgb.max(-1) - rgb.min(-1); a[rest & ((L > 150) | ((sat < 30) & (L > 90))), :3] = (242, 247, 248)
            save(a, name, anim)
    reskin('head/heads/orc/male', 'head_orc_m'); reskin('head/heads/orc/female', 'head_orc_f')
    reskin('head/heads/goblin/adult', 'head_goblin'); reskin('head/heads/troll/adult', 'head_troll')


def gen_cyclops():
    SKIN = {(39,25,32),(153,66,60),(204,134,101),(228,164,124),(249,213,186),(250,236,231)}
    W_, I_, D_ = (242,247,248), (86,134,174), (42,60,73)
    for sex, src in (('m', 'head/heads/human/male'), ('f', 'head/heads/human/female')):
        for anim in ANIMS:
            a = load(src + '/' + anim + '.png').copy()
            for d, r, f, sl in frames(anim):
                fr = a[sl]
                op = fr[..., 3] > 0
                eye = np.zeros((F, F), bool)
                for y, x in zip(*np.nonzero(op)):
                    if tuple(int(v) for v in fr[y, x, :3]) not in SKIN: eye[y, x] = True
                eb = bbox(eye)
                if eb is None: continue
                x0, y0, x1, y1 = eb
                # erase old eyes with the skin around them
                for y, x in zip(*np.nonzero(eye)):
                    fr[y, x, :3] = (249, 213, 186) if y > y0 else (228, 164, 124)
                if d == 'S':
                    cx = (x0 + x1) // 2
                    pts = {(-2, 0): W_, (-1, 0): I_, (0, 0): D_, (1, 0): I_, (2, 0): W_, (-1, 1): I_, (0, 1): D_, (1, 1): I_, (-2, 1): W_, (2, 1): W_,
                           (-1, -1): W_, (0, -1): I_, (1, -1): W_}
                    brow = [(-3, -2), (-2, -2), (-1, -2), (0, -2), (1, -2), (2, -2), (3, -2), (-3, -1), (3, -1)]
                    for (dx, dy), c in pts.items(): fr[y0 + 1 + dy, cx + dx, :3] = c
                    for dx, dy in brow: fr[y0 + 1 + dy, cx + dx, :3] = (153, 66, 60)
                    fr[y0 + 3, cx - 1, :3] = (204, 134, 101); fr[y0 + 3, cx, :3] = (204, 134, 101); fr[y0 + 3, cx + 1, :3] = (204, 134, 101)
                else:
                    s = 1 if d == 'E' else -1
                    fx = x1 if d == 'E' else x0   # front edge of the eye
                    pts = {(0, 0): D_, (-1, 0): I_, (-2, 0): W_, (0, 1): D_, (-1, 1): I_, (-2, 1): W_, (0, -1): I_, (-1, -1): W_}
                    for (dx, dy), c in pts.items(): fr[y0 + 1 + dy, fx + dx * s, :3] = c
                    for dx in range(-3, 2): fr[y0 - 1, fx + dx * s, :3] = (153, 66, 60)
            save(a, 'head_cyclops_' + sex, anim)


def gen_bull():
    def head(d):
        if d == 'S':
            sh = [ell(21, 22, 3.2, 2.2, g=1, bias=-.3), ell(43, 22, 3.2, 2.2, g=1, bias=-.3),
                  ell(32, 24, 9.5, 8.5, g=2), ell(32, 31.5, 6.2, 4.6, g=3, bias=.35, hi=.2)]
            ix = draw(sh)
            px = torgba(ix, SKP)
            for x in (26, 27): px[25, x, :3] = (242,247,248) if x == 26 else (42,60,73)
            for x in (36, 37): px[25, x, :3] = (242,247,248) if x == 37 else (42,60,73)
            px[26, 27, :3] = (42,60,73); px[26, 36, :3] = (42,60,73)
            for x in (25, 26, 27, 28, 35, 36, 37, 38): px[23, x, :3] = (204,134,101)
            for x in (29, 34): px[32, x, :3] = (39,25,32); px[33, x, :3] = (153,66,60)
            for x in range(29, 35): px[35, x, :3] = (39,25,32)
            hs = [cap(25, 18, 19, 15, 2.2, 1.8, g=1), cap(19, 15, 17, 9.5, 1.8, .7, g=1)]
            h = draw(hs); h |= 0; h2 = mirror(h, 63); h = np.where(h > 0, h, h2)
        elif d == 'E':
            sh = [ell(24, 21.5, 3, 2.2, g=1, bias=-.3), ell(30, 24, 9, 8.5, g=2), ell(39, 29.5, 5.6, 4.4, g=3, bias=.35, hi=.2)]
            ix = draw(sh)
            px = torgba(ix, SKP)
            px[24, 35, :3] = (42,60,73); px[25, 35, :3] = (42,60,73); px[24, 34, :3] = (242,247,248)
            for x in (33, 34, 35, 36): px[22, x, :3] = (204,134,101)
            px[29, 43, :3] = (39,25,32); px[30, 43, :3] = (153,66,60)
            for x in range(39, 44): px[32, x, :3] = (39,25,32)
            hs = [cap(30, 17, 34, 12.5, 2.2, 1.8, g=1), cap(34, 12.5, 39, 10, 1.8, .7, g=1)]
            h = draw(hs)
        else:  # N
            sh = [ell(21, 22, 3.2, 2.2, g=1, bias=-.3), ell(43, 22, 3.2, 2.2, g=1, bias=-.3), ell(32, 24, 9.5, 8.8, g=2)]
            ix = draw(sh); px = torgba(ix, SKP)
            hs = [cap(25, 18, 19, 15, 2.2, 1.8, g=1), cap(19, 15, 17, 9.5, 1.8, .7, g=1)]
            h = draw(hs); h2 = mirror(h, 63); h = np.where(h > 0, h, h2)
        return px, torgba(h)
    def mirror_rgba(a): return a[:, ::-1].copy()
    ST = {d: head(d) for d in 'SEN'}
    ST['W'] = (mirror_rgba(ST['E'][0]), mirror_rgba(ST['E'][1]))
    REF = {'S': (31.5, 15), 'N': (31.5, 15), 'E': (31, 15), 'W': (32, 15)}   # head bbox centre x / top in walk frame 0
    for anim in ANIMS:
        src = load('head/heads/human/male/%s.png' % anim)
        H = np.zeros_like(src); HO = np.zeros_like(src)
        for d, r, f, sl in frames(anim):
            bb = bbox(src[sl][..., 3] > 0)
            if bb is None: continue
            dx = int(round((bb[0] + bb[2]) / 2 - REF[d][0])); dy = bb[1] - REF[d][1]
            for dst, st in ((H, ST[d][0]), (HO, ST[d][1])):
                fr = dst[sl]
                ys, xs = np.nonzero(st[..., 3])
                for y, x in zip(ys, xs):
                    if 0 <= y + dy < F and 0 <= x + dx < F: fr[y + dy, x + dx] = st[y, x]
        save(H, 'head_bull', anim); save(HO, 'horns_bull', anim)


def gen_satyr():

    def hsh(x, y): return ((x * 73856093) ^ (y * 19349663)) >> 3 & 255
    for anim in ANIMS:
        pants = canon(load('legs/pants/male/%s.png' % anim)); bodyc = canon(load('body/bodies/male/%s.png' % anim)); body = bodyc > 0
        legs = np.zeros_like(pants); hoof = np.zeros_like(pants); clip = np.zeros(pants.shape, bool)
        for d, r, f, sl in frames(anim):
            p = pants[sl].copy(); b = body[sl]
            bb = bbox(p > 0)
            if bb is None: continue
            cx = (bb[0] + bb[2]) // 2
            for y in range(F):
                for x in range(F):
                    if p[y, x] >= 3 and hsh(x - cx, y) < 70: p[y, x] -= 1
                    elif p[y, x] == 4 and hsh(x - cx + 7, y) < 40: p[y, x] = 5
            # tail
            ty = bb[1] + 2
            if d == 'N': pts = [(cx, ty - 1, 4), (cx + 1, ty - 1, 3), (cx, ty - 2, 5), (cx + 1, ty - 2, 4), (cx, ty, 3), (cx+1, ty, 3)]
            elif d == 'E': pts = [(bb[0] - 1, ty, 4), (bb[0] - 2, ty - 1, 4), (bb[0] - 1, ty - 1, 3), (bb[0] - 2, ty - 2, 5)]
            elif d == 'W': pts = [(bb[2] + 1, ty, 4), (bb[2] + 2, ty - 1, 4), (bb[2] + 1, ty - 1, 3), (bb[2] + 2, ty - 2, 5)]
            else: pts = []
            tm = np.zeros((F, F), bool)
            for x, y, t in pts: p[y, x] = t; tm[y, x] = True
            ring = dil(tm) & (p == 0) & ~b if d != 'N' else np.zeros((F, F), bool)
            p[ring] = 1
            # shins: body below the pants become fur too; hooves: the lowest rows of each foot, narrowed
            bc = bodyc[sl]
            low = b & (pants[sl] == 0) & (np.arange(F)[:, None] >= bb[3] - 1)
            lb = bbox(low)
            h = np.zeros((F, F), np.uint8); cl_ = np.zeros((F, F), bool)
            if lb is not None:
                lab, n = label(low)
                for i in range(1, n + 1):
                    m = lab == i; fb = bbox(m)
                    hy = fb[3] - 2
                    shin = m & (np.arange(F)[:, None] < hy)
                    p[shin] = np.where(bc[shin] == 1, 1, np.maximum(3, bc[shin]))
                    foot = m & (np.arange(F)[:, None] >= hy)
                    cl_ |= foot
                    cols = np.nonzero(m[max(fb[1], hy - 1)])[0]
                    if not len(cols): cols = np.nonzero(foot.any(0))[0]
                    ax = int(round(cols.mean()))
                    if d == 'E': ax += 1
                    if d == 'W': ax -= 1
                    x0, x1 = ax - 2, ax + 2
                    for y in range(hy, fb[3] + 1):
                        for x in range(x0, x1 + 1):
                            edge = x in (x0, x1) or y == fb[3]
                            h[y, x] = 1 if edge else (4 if y == hy else 3)
                    if d in 'SN': h[fb[3] - 1, ax] = 1
            legs[sl] = p; hoof[sl] = h; clip[sl] = cl_
        save(legs, 'goat_legs', anim); save(hoof, 'hooves', anim)
        c = np.zeros(clip.shape + (4,), np.uint8); c[clip] = (255, 0, 255, 255); save(c, 'clip_feet', anim)


def gen_horse():
    FF = 96; GY = 88
    def leg(hx, hy, phase, fore, far, s=1):
        """side-view leg: -> shapes (coat), hoof shapes. s: facing (+1 east)"""
        a = math.sin(2*math.pi*phase) * 0.42 if phase is not None else 0
        lift = max(0.0, math.cos(2*math.pi*phase)) if phase is not None else 0
        L1, L2 = 9.5, 9.5
        th = a + (0.10 if fore else -0.18)             # upper segment angle from vertical (+ = forward)
        kx, ky = hx + s*math.sin(th)*L1, hy + math.cos(th)*L1
        bend = lift * 0.9
        th2 = (th*0.2 - bend) if fore else (th*0.2 + 0.25 + bend*0.2)
        if not fore: th2 = th*0.3 + 0.22 - bend*0.9
        fx, fy = kx + s*math.sin(th2)*L2, ky + math.cos(th2)*L2
        over = fy + 2.5 - GY
        if over > 0: fy -= over; ky -= over*0.5
        b = -.55 if far else 0
        g = 1 if far else 4
        sh = [cap(hx, hy, kx, ky, 3.9 if not fore else 3.2, 2.3, g=g, bias=b), cap(kx, ky, fx, fy, 2.3, 1.9, g=g, bias=b)]
        hoof = [cap(fx, fy + 1.0, fx + s*1.0, fy + 2.2, 2.3, 2.3, g=g, bias=b - .2)]
        return sh, hoof
    def side(phase):
        bobv = 0 if phase is None else (1 if math.sin(4*math.pi*phase) > 0.3 else 0)
        ph = (lambda o: None) if phase is None else (lambda o: phase + o)
        coat, dark = [], []
        by = bobv
        for (hx, hy, o, fore, far) in ((35, 66, .5, False, True), (60, 67, .75, True, True)):
            s_, h_ = leg(hx + 2, hy + by, ph(o), fore, True); coat += s_; dark += h_
        tail = [cap(28, 57 + by, 23, 63 + by, 2.4, 2.6, g=2, bias=-.1), cap(23, 63 + by, 22, 76 + by, 2.6, 1.2, g=2, bias=-.1)]
        body = [ell(35, 60.5 + by, 9.2, 9.4, g=3), ell(46, 63 + by, 14, 8.2, g=3), ell(58, 61 + by, 7.8, 9.8, g=3), cap(59, 57 + by, 61.5, 48 + by, 6.6, 5.6, g=3)]
        body = [dict(b, gy=61.5 + by, gr=8.5) for b in body]
        near = []
        for (hx, hy, o, fore, far) in ((33, 66, 0, False, False), (59, 68, .25, True, False)):
            s_, h_ = leg(hx, hy + by, ph(o), fore, False); near += s_; dark += [dict(h, g=5) for h in h_]
        return coat + body + near, dark + tail, bobv
    def front(phase, back=False):
        lift = [0, 0]
        if phase is not None:
            lift = [max(0, math.sin(2*math.pi*phase)) * 2.5, max(0, -math.sin(2*math.pi*phase)) * 2.5]
        bobv = 0 if phase is None else (1 if math.sin(4*math.pi*phase) > 0.3 else 0)
        coat, dark = [], []
        if not back:
            coat += [ell(48, 56 + bobv, 14, 9, g=1, bias=-.35)]
            for i, x in enumerate((37.5, 58.5)):
                l = lift[1 - i]
                coat += [cap(x, 66, x, 82 - l, 2.6, 1.9, g=1, bias=-.55)]; dark += [cap(x, 83.5 - l, x, 84.6 - l, 1.9, g=1, bias=-.5)]
            coat += [ell(48, 65 + bobv, 12, 9, g=3), cap(48, 60 + bobv, 48, 52 + bobv, 8, 7, g=3)]
            for i, x in enumerate((42, 54)):
                l = lift[i]
                coat += [cap(x, 70 + bobv, x, 77 - l, 3.3, 2.5, g=4), cap(x, 77 - l, x, 84.5 - l, 2.2, 1.8, g=4)]; dark += [cap(x, 86 - l, x, 87 - l, 2.0, g=5)]
        else:
            coat += [ell(48, 53 + bobv, 12.5, 8, g=1, bias=-.2)]
            for i, x in enumerate((43.5, 52.5)):
                l = lift[1 - i]
                coat += [cap(x, 62, x, 78 - l, 2.3, 1.7, g=1, bias=-.55)]; dark += [cap(x, 79.5 - l, x, 80.5 - l, 1.8, g=1, bias=-.5)]
            coat += [ell(48, 64 + bobv, 13.5, 10, g=3)]
            for i, x in enumerate((40.5, 55.5)):
                l = lift[i]
                coat += [cap(x, 69 + bobv, x - .5 if i == 0 else x + .5, 78 - l, 3.8, 2.5, g=4), cap(x, 78 - l, x, 84.5 - l, 2.2, 1.8, g=4)]; dark += [cap(x, 86 - l, x, 87 - l, 2.0, g=5)]
            dark += [cap(48, 60 + bobv, 48, 66 + bobv, 2.4, 2.8, g=6), cap(48, 66 + bobv, 48.5, 79 + bobv, 2.8, 1.3, g=6)]
        return coat, dark, bobv
    def render2(coat, dark):
        """two index maps with outlines from the joint picture"""
        al = [dict(s, k=0) for s in coat] + [dict(s, k=1) for s in dark]
        al.sort(key=lambda s: s['g'])
        Y, X = np.mgrid[0:FF, 0:FF].astype(np.float32) + 0.5
        ix = np.zeros((FF, FF), np.uint8); grp = np.zeros((FF, FF), np.int16); kind = np.zeros((FF, FF), np.uint8)
        for s in al:
            m, v = _inside(s, X, Y)
            if 'gy' in s: v = (s['gy'] - Y) / s['gr']
            v = v + s.get('bias', 0)
            tone = np.where(v > .45, 5, np.where(v < -.35, 3, np.where(v < -.9, 2, 4))).astype(np.uint8)
            tone = np.where(v < -.85, 2, tone)
            ix[m] = tone[m]; grp[m] = s['g']; kind[m] = s['k']
        m = ix > 0; e = m & dil(~m)
        for dy, dx in ((0, 1), (1, 0), (0, -1), (-1, 0)):
            shg = np.roll(grp, (dy, dx), (0, 1)); e |= m & (shg > grp) & (shg > 0)
        ix[e] = 1
        return np.where(kind == 0, ix, 0).astype(np.uint8), np.where(kind == 1, ix, 0).astype(np.uint8)
    BOB = {}
    for anim, n in ANIMS.items():
        sheets = {k: np.zeros((4*FF, n*FF), np.uint8) for k in ('horse_bg', 'horse_fg', 'horsed_bg', 'horsed_fg')}
        bob = {d: [0]*n for d in DIRS}
        for r, d in enumerate(DIRS):
            for f in range(n):
                phase = None if (anim != 'walk' or f == 0) else (f - 1) / 8.0
                if d in 'EW': c, dk, b = side(phase)
                else: c, dk, b = front(phase, back=(d == 'N'))
                ci, di = render2(c, dk)
                if d == 'W': ci, di = ci[:, ::-1], di[:, ::-1]
                lay = 'fg' if d == 'N' else 'bg'
                sheets['horse_' + lay][r*FF:r*FF+FF, f*FF:f*FF+FF] = ci
                sheets['horsed_' + lay][r*FF:r*FF+FF, f*FF:f*FF+FF] = di
                bob[d][f] = b
        for k, v in sheets.items(): save(v, k, anim)
        BOB[anim] = bob
    _bob_out = BOB
    # clip of the human legs: pants and everything below the hands
    for b_, pth, bod in (('m', 'legs/pants/male/%s.png', 'body/bodies/male/%s.png'), ('f', 'legs/pants/thin/%s.png', 'body/bodies/female/%s.png')):
        for anim in ANIMS:
            pants = load(pth % anim)[..., 3] > 0
            c = np.zeros(pants.shape + (4,), np.uint8)
            for d, r, f, sl in frames(anim):
                p = pants[sl]; bb = bbox(p)
                if bb is None: continue   # LR-233: a frame without legs (an empty cell of a sheet)
                m = p.copy(); m[bb[1] + 5:, :] = True
                # rows of the hips: only between the outer pants columns
                c[sl][m] = (255, 0, 255, 255)
            save(c, 'clip_legs_' + b_, anim)
    return _bob_out


def gen_clothes():
    def hsh(x, y): return (((x * 73856093) ^ (y * 19349663)) >> 3) & 255
    def C(p, anim): return canon(load(p % anim if '%' in p else p + '/' + anim + '.png'))
    def union(a, b): return np.where(b > 0, b, a)
    def reoutline(ix):
        m = ix > 0; e = m & dil(~m); o = ix.copy(); o[e] = 1
        inner = m & ~e & (ix == 1) & ~dil(~m, 2)
        return o
    def rows_of(sl_arr): return np.arange(F)[:, None] * np.ones((1, F), int)
    YY = np.arange(F)[:, None] * np.ones((1, F), int); XX = np.arange(F)[None, :] * np.ones((F, 1), int)
    SRC = {
     'm': dict(body='body/bodies/male', top_s='torso/clothes/sleeveless/sleeveless2/male', top_l='torso/clothes/longsleeve/longsleeve/male', skirt='legs/skirts/plain/male', dress=None, pants='legs/pants/male'),
     'f': dict(body='body/bodies/female', top_s='torso/clothes/tunic/female/%s/gray.png', top_l='torso/clothes/longsleeve/longsleeve/female', skirt='legs/skirts/plain/thin', dress='dress/slit/female/%s/gray.png', pants='legs/pants/thin'),
    }
    for b in 'mf':
        for k, lay in (('top_s', 'sleeveless' if b == 'm' else 'tunic'), ('top_l', 'shirt_long'), ('skirt', 'skirt')):
            SRC[b][k] = L2[lay]['paths'][b]['walk'].replace('walk', '%s')
        if b == 'f': SRC[b]['dress'] = L2['dress']['paths']['f']['walk'].replace('walk', '%s')
    def per_frame(anim, fn, *srcs):
        """fn(d, frames of srcs..., out dict) for each frame; returns dict name -> sheet"""
        outs = {}
        for d, r, f, sl in frames(anim):
            res = fn(d, *[s[sl] for s in srcs])
            for k, v in res.items():
                if k not in outs: outs[k] = np.zeros(srcs[0].shape[:2], np.uint8)
                outs[k][sl] = v
        return outs
    def cut_shoulder(d, t, n=11):
        """bare right shoulder (exomis, nebris, pelt)"""
        bb = bbox(t > 0); o = t.copy()
        if bb is None: return o
        x0, y0, x1, y1 = bb
        if d == 'S': o[((XX - x0) + (YY - y0) * 1.3 < n)] = 0
        elif d == 'N': o[((x1 - XX) + (YY - y0) * 1.3 < n)] = 0
        elif d == 'E': o[(YY - y0 < 6) & (XX < (x0 + x1) // 2 + 3) | (YY - y0 < 3)] = 0
        return np.where(o > 0, reoutline(o), 0)
    def folds(ix, cx, y_from, step=4):
        o = ix.copy()
        m = (o >= 4) & (YY > y_from) & ((XX - cx) % step == 0)
        o[m] = 3
        return o
    for b in 'mf':
        S_ = SRC[b]
        for anim in ANIMS:
            body = C(S_['body'], anim); tops = C(S_['top_s'], anim); topl = C(S_['top_l'], anim); skirt = C(S_['skirt'], anim)
            head = C('head/heads/human/male' if b == 'm' else 'head/heads/human/female', anim)
            # exomis / hide wrap, nebris and pelt with spots
            def ex(d, t, sk):
                top = cut_shoulder(d, t, 11 if b == 'm' else 6)
                full = union(sk, top)
                spots = np.zeros_like(top)
                m = (top >= 3) & ((XX * 3 + YY * 5) % 11 == 0)
                spots[m] = 4
                return {'exomis': full, 'wrap': top, 'wrap_spots': spots}
            for k, v in per_frame(anim, ex, tops, skirt).items(): save(v, k + '_' + b, anim)
            # kaftan: long sleeves + skirt, front opening, trim
            def kaf(d, t, sk, bd):
                full = union(sk, t); bb = bbox(full > 0); trim = np.zeros_like(full)
                if bb is None: return {'kaftan': full, 'kaftan_trim': trim}
                x0, y0, x1, y1 = bb
                tb = bbox(t > 0); cx = (tb[0] + tb[2] + 1) // 2 if tb else (x0 + x1) // 2
                inner = (full >= 2)
                if d == 'S':
                    trim[inner & (XX == cx + 1) & (YY > y0 + 1)] = 4; full[inner & (XX == cx) & (YY > y0 + 1)] = 2
                    trim[inner & (abs(XX - cx - 1) == (y0 + 5 - YY)) & (YY <= y0 + 5) & (YY > y0)] = 4
                elif d == 'E': trim[inner & (XX == x1 - 3) & (YY > y0 + 3) & (YY > (tb[3] if tb else y0) - 6)] = 4
                elif d == 'W': trim[inner & (XX == x0 + 3) & (YY > y0 + 3) & (YY > (tb[3] if tb else y0) - 6)] = 4
                hem = inner & ~np.roll(inner, -2, 0) & (YY > y1 - 5)
                trim[hem] = 4
                trim[inner & np.roll(hem, 1, 0) & (YY > y1 - 5) & (XX % 2 == 0)] = 5
                return {'kaftan': full, 'kaftan_trim': trim}
            for k, v in per_frame(anim, kaf, topl, skirt, body).items(): save(v, k + '_' + b, anim)
            # shenti: kilt with a front flap
            def shen(d, sk):
                o = sk.copy(); bb = bbox(o > 0)
                if bb is None: return {'shenti': o}
                x0, y0, x1, y1 = bb; cx = (x0 + x1 + 1) // 2
                inner = o >= 2
                if d == 'S':
                    w = np.clip((YY - y0) // 3 + 1, 1, 3)
                    fl = inner & (abs(XX - cx) <= w); o[fl] = 5; o[inner & (abs(XX - cx) == w + 1)] = 2
                elif d in 'EW':
                    fx = x1 - 3 if d == 'E' else x0 + 3
                    o[inner & (abs(XX - fx) <= 1)] = 5; o[inner & (XX == (fx - 2 if d == 'E' else fx + 2))] = 2
                o[inner & (YY == y0 + 1)] = 2
                return {'shenti': o}
            for k, v in per_frame(anim, shen, skirt).items(): save(v, k + '_' + b, anim)
            # usekh: broad collar
            def us(d, bd, hd):
                o = np.zeros_like(bd); tr = np.zeros_like(bd); bb = bbox(bd > 0); hb = bbox(hd > 0)
                if bb is None or hb is None: return {'usekh': o, 'usekh_trim': tr}
                cx = (hb[0] + hb[2]) / 2.0; ny = bb[1] + (1 if d in 'SN' else 2)
                rx = 8.5 if d in 'SN' else 5.5
                q = ((XX + .5 - cx - .5) / rx) ** 2 + ((YY - ny) / 6.0) ** 2
                m = (bd > 0) & (q <= 1) & (YY >= ny - 1) & (hd == 0)
                o[m] = 4; o[m & (q > .72)] = 1
                tr[m & (q > .25) & (q <= .5)] = 4
                return {'usekh': o, 'usekh_trim': tr}
            for k, v in per_frame(anim, us, body, head).items(): save(v, k + '_' + b, anim)
            if b == 'f':
                dress = C(S_['dress'], anim); slong = C(L2['skirt_long']['paths']['f']['walk'].replace('walk', '%s'), anim)
                def pep(d, dr, sl_):
                    o = dr.copy(); o0 = union(sl_, dr); tr = np.zeros_like(o); bb = bbox(o > 0)
                    if bb is None: return {'peplos': o, 'peplos_trim': tr, 'sarafan': o, 'sarafan_trim': tr}
                    x0, y0, x1, y1 = bb; cx = (x0 + x1 + 1) // 2; inner = o >= 2
                    yo = y0 + 11
                    bb0 = bbox(o0 > 0); y1 = bb0[3]; inner0 = o0 >= 2
                    p = folds(o0, cx, yo + 1, 3)
                    p[inner & (YY <= yo) & (p == 3)] = 4; p[inner & (YY <= yo) & (YY >= yo - 4) & (p == 4) & ((XX - cx) % 5 == 0)] = 5
                    p[inner0 & (YY == yo)] = 1; p[inner0 & (YY == yo - 1)] = 5
                    hem0 = inner0 & ~np.roll(inner0, -2, 0) & (YY > y1 - 4); hem = inner & ~np.roll(inner, -2, 0) & (YY > bb[3] - 4)
                    trp = np.zeros_like(o); trp[hem0] = 4; trp[inner0 & np.roll(hem0, 1, 0) & (YY > y1 - 5) & ((XX - cx) % 2 == 0)] = 4; tr = trp; y1 = bb[3]
                    top = inner & (YY <= y0 + 2)
                    if top.any():
                        xs = np.nonzero(top.any(0))[0]
                        for fx in ((xs.min() + 1, xs.max() - 1) if d in 'SN' else ((xs.min() + xs.max()) // 2,)):
                            ys = np.nonzero(inner[:, fx])[0]
                            if len(ys): tr[ys.min(), fx] = 5; tr[min(ys.min() + 1, F - 1), fx] = 4
                    # sarafan: straps (no sleeves), front band and hem
                    s_ = o.copy(); st = np.zeros_like(o)
                    if d == 'S': st[inner & (abs(XX - cx) <= 0) & (YY > y0 + 3)] = 4; st[inner & (abs(XX - cx) == 1) & (YY > y0 + 3)] = 3
                    st[hem] = 4; st[inner & np.roll(hem, 2, 0) & (YY > y1 - 6)] = 4
                    return {'peplos': p, 'peplos_trim': tr, 'sarafan': s_, 'sarafan_trim': st}
                for k, v in per_frame(anim, pep, dress, slong).items(): save(v, k, anim)
    # headwear from the head mask (adult heads share the frame)
    for anim in ANIMS:
        head = C('head/heads/human/male', anim); hood = C('hat/cloth/hood/adult', anim); body = C('body/bodies/male', anim)
        def hw(d, hd, ho, bd):
            res = {}
            hb = bbox(hd > 0)
            Z = lambda: np.zeros_like(hd)
            names = ['wreath', 'wreath_flowers', 'fur_cap', 'fur_cap_trim', 'nemes', 'nemes_stripes', 'bashlyk']
            if hb is None: return {n: Z() for n in names}
            x0, y0, x1, y1 = hb; cx = (x0 + x1) / 2.0
            hm = hd > 0
            # wreath: a leafy band round the crown
            w = Z(); fl = Z()
            band = dil(hm, 1) & (YY >= y0 + 3) & (YY <= y0 + 6)
            if d == 'S': band &= ~((abs(XX - cx) < 6) & (YY >= y0 + 6))
            if d == 'N': band = dil(hm, 1) & (YY >= y0 + 4) & (YY <= y0 + 7)
            w[band] = 4
            w[band & ((XX + YY * 2) % 3 == 0)] = 5; w[band & ((XX * 2 + YY) % 5 == 0)] = 3
            e = band & dil(~band) & ((XX + YY) % 3 != 0)
            w[e] = 1
            top = band & ~np.roll(band, 1, 0) & ((XX - int(cx)) % 3 == 0)      # leaf tips above
            tips = np.roll(top, -1, 0); w[tips & (w == 0)] = 4
            fl[band & ((XX - int(cx)) % 5 == 2) & (YY == y0 + 4)] = 5
            res['wreath'] = w; res['wreath_flowers'] = fl
            # fur cap: dome + fur brim
            c = Z(); t = Z()
            dome = dil(hm, 1) & (YY <= y0 + 5); dome |= np.roll(dome, -1, 0) & (YY >= y0 - 2) & (abs(XX - cx) < 8)
            c[dome] = 4; c[dome & (XX < cx - 3) & (YY < y0 + 3)] = 5; c[dome & (XX > cx + 5)] = 3
            c[dome & dil(~dome)] = 1
            brim = dil(hm, 2) & (YY >= y0 + 3) & (YY <= y0 + 7)
            t[brim] = 4; t[brim & (YY <= y0 + 4)] = 5; t[brim & ((XX * 3 + YY) % 4 == 0) & (YY == y0 + 5)] = 5; t[brim & (YY == y0 + 7) & ((XX % 3) != 0)] = 3
            t[brim & dil(~brim) & ((YY == y0 + 7) | (YY == y0 + 3)) & (XX % 4 == 0)] = 1
            res['fur_cap'] = c; res['fur_cap_trim'] = t
            # nemes
            n = Z(); st = Z()
            cap_ = dil(hm, 1) & (YY <= y0 + 6)
            if d == 'S':
                lap = ((abs(XX - cx) >= 8) & (abs(XX - cx) <= 12 - (YY - y0 - 6) // 6) & (YY > y0 + 5) & (YY <= y0 + 25))
                fore = hm & (YY <= y0 + 9) & (abs(XX - cx) >= 7)
                m = cap_ | lap | fore
            elif d == 'N':
                m = cap_ | ((abs(XX - cx) <= 11 - (YY - y0 - 8) // 5) & (YY > y0 + 5) & (YY <= y0 + 24))
            else:
                s = 1 if d == 'E' else -1
                bx = (XX - cx) * -s          # + = behind the head
                m = cap_ | ((bx >= 2) & (bx <= 10 - (YY - y0 - 8) // 5) & (YY > y0 + 5) & (YY <= y0 + 24))
            n[m] = 4; n[m & dil(~m)] = 1
            st[(n == 4) & ((YY - y0) % 3 == 0)] = 4
            res['nemes'] = n; res['nemes_stripes'] = st
            # bashlyk: the LPC hood with a peak and lappets
            bsh = ho.copy(); hb2 = bbox(bsh > 0)
            if hb2 is not None:
                hx0, hy0, hx1, hy1 = hb2; hcx = (hx0 + hx1) // 2
                ex = Z()
                ex[(abs(XX - hcx - (0 if d in 'SN' else (-2 if d == 'E' else 2))) <= 1 + (YY - hy0 + 3) // 2) & (YY >= hy0 - 3) & (YY <= hy0)] = 4
                if d == 'S':
                    for sx in (hx0 + 2, hx1 - 2): ex[(abs(XX - sx) <= 1) & (YY >= hy1 - 1) & (YY <= hy1 + 9)] = 4
                elif d == 'N': ex[(abs(XX - hcx) <= 3 - (YY - hy1) // 4) & (YY >= hy1 - 1) & (YY <= hy1 + 10)] = 4
                else:
                    sx = hx1 - 3 if d == 'E' else hx0 + 3
                    ex[(abs(XX - sx) <= 1) & (YY >= hy1 - 1) & (YY <= hy1 + 9)] = 4
                ex[(ex > 0) & (bsh > 0)] = 0
                exo = ex.copy(); exo[(ex > 0) & dil(ex == 0) & (bsh == 0) & ~dil(bsh > 0)] = 1
                m2 = ex > 0; exo[m2 & dil(~(m2 | (bsh > 0)))] = 1
                bsh = np.where(exo > 0, exo, bsh)
            res['bashlyk'] = bsh
            return res
        for k, v in per_frame(anim, hw, head, hood, body).items(): save(v, k, anim)


def hands(b, anim):
    """The hand in each frame (from the LPC bracers): {(dir, col): (hx, hy, dx, dy) along the forearm or None}.
    Module level for tools/content_gen/char_art/build.py too (SS must be set)."""
    br = load(L2['bracers']['paths'][b][anim])[..., 3] > 0
    body = load(L2['body']['paths'][b][anim])[..., 3] > 0
    out = {}
    for d, r, f, sl in frames(anim):
        m = br[sl]; bb = bbox(body[sl])
        if not m.any() or bb is None: out[(d, f)] = None; continue
        lab, n = label(m)
        blobs = []
        for i in range(1, n + 1):
            ys, xs = np.nonzero(lab == i)
            if len(ys) >= 3: blobs.append((xs.mean(), ys.mean(), xs, ys))
        if not blobs: out[(d, f)] = None; continue
        blob = min(blobs, key=lambda q: q[0]) if d == 'W' else max(blobs, key=lambda q: q[0])
        cx = (bb[0] + bb[2]) / 2.0 if anim == 'walk' else 31.5
        shx = {'S': cx + 9, 'N': cx + 9, 'E': cx, 'W': cx}[d]; shy = bb[1] + 4
        far = np.argmax((blob[2] - shx) ** 2 + (blob[3] - shy) ** 2)
        hx, hy = float(blob[2][far]), float(blob[3][far])
        dx, dy = hx - shx, hy - shy; L = math.hypot(dx, dy) or 1
        dx, dy = dx / L, dy / L
        out[(d, f)] = (hx + dx * 2.5, hy + dy * 2.5, dx, dy)
    return out


def work_hands(body, fallback):
    """The working hand in the LPC slash frames: the part of the body that moved from the rest frame (col 0), its point
    farthest from the shoulders; the far arm swings in some rows, which has no bracer. body: the slash body sheet RGBA.
    -> {(dir, col): (hx, hy, dx, dy)} like lpc_own.hands."""
    out = {}
    for r, d in enumerate('NWSE'):
        rest = body[r * F:(r + 1) * F, 0:F, 3] > 0
        ys, xs = np.nonzero(rest)
        top = ys.min(); cx = xs.mean()
        sh = (cx, top + 6)
        grow = rest.copy()
        for _ in range(1):
            o = grow.copy(); o[1:] |= grow[:-1]; o[:-1] |= grow[1:]; o[:, 1:] |= grow[:, :-1]; o[:, :-1] |= grow[:, 1:]; grow = o
        for c in range(body.shape[1] // F):
            m = body[r * F:(r + 1) * F, c * F:(c + 1) * F, 3] > 0
            mv = m & ~grow
            lab, n = label(mv)
            if n:
                sizes = [(lab == i).sum() for i in range(1, n + 1)]
                b = int(np.argmax(sizes)) + 1
            if not n or max(sizes) < 6:
                out[(d, c)] = fallback.get((d, c)); continue
            yy, xx = np.nonzero(lab == b)
            k = np.argmax((xx - sh[0]) ** 2 + (yy - sh[1]) ** 2)
            hx, hy = float(xx[k]), float(yy[k])
            # the fist: the moved pixels within 3 px of the tip, their middle
            near = (xx - hx) ** 2 + (yy - hy) ** 2 <= 9
            hx, hy = float(xx[near].mean()), float(yy[near].mean())
            dx, dy = hx - sh[0], hy - sh[1]; L = math.hypot(dx, dy) or 1
            out[(d, c)] = (hx, hy, dx / L, dy / L)
    return out


def gen_tools():
    W_, M_, G_ = 1, 2, 3   # wood, metal, glow layers
    def tool_fn(name):
        """(u, v, sx, sy) -> (layer, tone) or None. u along the tool from the grip, v across; sx, sy screen offset from the hand"""
        def shaft(u, v, a, b, r=0.8): return (W_, 4 if v <= 0 else 3) if a <= u <= b and abs(v) <= r else None
        def f_spear(u, v, sx, sy):
            if 24 <= u <= 31 and abs(v) <= (31 - u) * 0.32 + 0.3: return (M_, 5 if v < 0 else 4)
            return shaft(u, v, -16, 24)
        def f_staff(u, v, sx, sy):
            if (u - 25) ** 2 + v * v <= 4.2: return (W_, 5 if v < 0 else 4)
            return shaft(u, v, -16, 24, 0.9)
        def f_stick(u, v, sx, sy): return shaft(u, v, -6, 15)
        def f_sword(u, v, sx, sy):
            if 2 <= u <= 3.3 and abs(v) <= 3: return (G_, 4)
            if 3.3 < u <= 19 and abs(v) <= min(1.4, (19.6 - u) * 0.6): return (M_, 5 if v < 0 else 4)
            if -3.2 <= u <= -2 and abs(v) <= 1.2: return (G_, 4)
            return shaft(u, v, -2, 2, 0.8)
        def f_knife(u, v, sx, sy):
            if 2 < u <= 9 and abs(v) <= min(1.1, (9.5 - u) * 0.5): return (M_, 5 if v < 0 else 4)
            return shaft(u, v, -1.5, 2, 0.8)
        def f_axe(u, v, sx, sy):
            if 8.5 <= u <= 14 and 0.4 <= v <= 6 and (v - 0.4) >= abs(u - 11.2) * 1.0 - 1.8 and v <= 6 - abs(u - 11.2) * 0.25: return (M_, 5 if v > 4 else 4)
            return shaft(u, v, -4, 14)
        def f_hammer(u, v, sx, sy):
            if 9.5 <= u <= 14 and abs(v) <= 3.6: return (M_, 5 if u > 12.4 else 4)
            return shaft(u, v, -3, 12)
        def f_pick(u, v, sx, sy):
            if abs(u - 12.5 + (v * v) * 0.06) <= 1.1 - abs(v) * 0.08 and abs(v) <= 7: return (M_, 5 if u > 12.5 else 4)
            return shaft(u, v, -4, 13.5)
        def f_spade(u, v, sx, sy):
            if 12 <= u <= 19 and abs(v) <= min(2.6, (19.8 - u) * 1.2): return (M_, 5 if v < 0 else 4)
            return shaft(u, v, -9, 12)
        def f_fork(u, v, sx, sy):
            if 12 <= u <= 13.2 and abs(v) <= 3.4: return (M_, 4)
            if 13.2 < u <= 20 and min(abs(v - 3), abs(v), abs(v + 3)) <= 0.55: return (M_, 5)
            return shaft(u, v, -9, 12)
        def f_sickle(u, v, sx, sy):
            r = math.hypot(u - 7.5, v - 1.5); a = math.atan2(v - 1.5, u - 7.5)
            if 3.6 <= r <= 5.2 and (a > -2.9 and a < 1.3): return (M_, 5 if r > 4.5 else 4)
            return shaft(u, v, -2, 4)
        def f_saw(u, v, sx, sy):
            if 2 < u <= 15 and -1.2 <= v <= 2.2 + (0.8 if int(u) % 2 == 0 else 0): return (M_, 5 if v < 0 else 4)
            return shaft(u, v, -2.5, 2, 1.6)
        def f_rod(u, v, sx, sy):
            if 0 <= u <= 30 and abs(v) <= 0.55: return (W_, 4)
            return shaft(u, v, -4, 0, 0.8)
        def f_torch(u, v, sx, sy):
            if 8 <= u <= 15 and abs(v) <= min(2.6, (15.5 - u) * 0.6 + 0.4): return (G_, 5 if abs(v) < 1 and u < 13 else 4)
            if 6.5 <= u < 8 and abs(v) <= 1.6: return (W_, 3)
            return shaft(u, v, -4, 8)
        def f_needle(u, v, sx, sy): return (M_, 5) if 0 <= u <= 6 and abs(v) <= 0.5 else None
        def f_spindle(u, v, sx, sy):
            if 1 <= u <= 3.5 and abs(v) <= 2.4: return (W_, 5)
            if -5 <= u <= 0 and abs(v) <= 1.5 - abs(u + 2.5) * 0.4: return (G_, 4)
            return shaft(u, v, -7, 7, 0.55)
        def f_bow(u, v, sx, sy):
            c = 4.5 * (1 - (u / 14.0) ** 2)
            if abs(u) <= 14 and abs(v - c + 1) <= 0.85: return (W_, 4 if v > c - 1 else 5)
            if abs(u) <= 13.5 and abs(v + 1.3) <= 0.5: return (M_, 5)
            return None
        def f_bread(u, v, sx, sy):
            return (G_, 5 if sy < 0 else 4) if (sx / 3.4) ** 2 + ((sy - 1) / 2.3) ** 2 <= 1 else None
        def f_basket(u, v, sx, sy):
            if ((sx) / 4.6) ** 2 + ((sy - 6) / 3.4) ** 2 <= 1 and sy >= 4: return (W_, 5 if int(sx + 20) % 2 == 0 else 4)
            if abs(math.hypot(sx / 4.2, (sy - 4) / 4.0) - 1) < 0.16 and sy < 4.5: return (W_, 3)
            return None
        def f_bucket(u, v, sx, sy):
            if 3.5 <= sy <= 10 and abs(sx) <= 4.4 - (sy - 3.5) * 0.18: return (M_, 4) if int(sy) in (5, 9) else (W_, 5 if sx < -1 else 4)
            if abs(math.hypot(sx / 4.0, (sy - 3.5) / 3.6) - 1) < 0.17 and sy < 4: return (M_, 3)
            return None
        return locals()['f_' + name]
    TOOLS = ['spear', 'hammer', 'staff', 'bread', 'sickle', 'axe', 'knife', 'sword', 'bow', 'stick', 'pick', 'spade', 'fork', 'rod', 'needle', 'spindle', 'saw', 'torch', 'basket', 'bucket']
    UPRIGHT = {'spear': 0, 'staff': 0, 'stick': 0, 'bow': 0, 'rod': 25, 'fork': 0, 'spade': 0, 'torch': 0}   # carried upright (deg forward tilt); others swing with the arm
    def rot(dx, dy, deg):
        a = math.radians(deg); return dx * math.cos(a) - dy * math.sin(a), dx * math.sin(a) + dy * math.cos(a)
    for b in 'mf':
        H = {anim: hands(b, anim) for anim in ANIMS}
        H['slash'] = work_hands(load(L2['body']['paths'][b]['slash']), H['slash'])   # LR-183: the arm that swings
        BODY = {anim: load(L2['body']['paths'][b][anim])[..., 3] > 0 for anim in ANIMS}
        for t in TOOLS:
            fn = tool_fn(t)
            for anim, n in ANIMS.items():
                sheets = [np.zeros((4 * F, n * F), np.uint8) for _ in range(3)]
                for d, r, f, sl in frames(anim):
                    h = H[anim][(d, f)]
                    if h is None: continue
                    hx, hy, ax, ay = h
                    face = {'E': 1, 'W': -1, 'S': 1, 'N': 1}[d]
                    if anim == 'thrust' and t not in ('bread', 'basket', 'bucket'):   # LR-233: a thrust points along the forearm
                        tx, ty = ax, ay
                    elif anim in ('shoot', 'spellcast', 'hurt') and t in UPRIGHT:   # LR-233: the bow drawn, the staff raised, upright
                        tx, ty = rot(0, -1, 0)
                    elif anim == 'walk' or t in ('bread', 'basket', 'bucket'):
                        if t in UPRIGHT: tx, ty = rot(0, -1, UPRIGHT[t] * face)
                        else: tx, ty = rot(0, -1, 35 * face)
                    else:
                        c1, c2 = rot(ax, ay, -65), rot(ax, ay, 65)
                        tx, ty = c1 if c1[1] < c2[1] else c2
                        if t in UPRIGHT and t != 'torch': tx, ty = rot(ax, ay, 0) if ay < 0.3 else (c1 if c1[1] < c2[1] else c2)
                    lay = np.zeros((F, F), np.uint8); tone = np.zeros((F, F), np.uint8)
                    for y in range(F):
                        for x in range(F):
                            sx, sy = x + .5 - hx, y + .5 - hy
                            if abs(sx) > 34 or abs(sy) > 34: continue
                            u = sx * tx + sy * ty; v = (sx * -ty + sy * tx) * face
                            q = fn(u, v, sx, sy)
                            if q: lay[y, x], tone[y, x] = q
                    m = lay > 0
                    edge = dil(m) & ~m
                    # outline pixels take the layer of a neighbour
                    for y, x in zip(*np.nonzero(edge)):
                        for dy_, dx_ in ((0, 1), (1, 0), (0, -1), (-1, 0)):
                            yy, xx = y + dy_, x + dx_
                            if 0 <= yy < F and 0 <= xx < F and m[yy, xx]: lay[y, x] = lay[yy, xx]; tone[y, x] = 1; break
                    if (d == 'E' and hx < 30) or (d == 'W' and hx > 33):   # LR-183: in the far hand, behind the body
                        lay[BODY[anim][sl]] = 0
                    for k in range(3): sheets[k][sl] = np.where(lay == k + 1, tone, 0)
                for k, nm in enumerate(('w', 'm', 'g')): save(sheets[k], 'tool_%s_%s_%s' % (t, nm, b), anim)


def main():
    global SS
    ap = argparse.ArgumentParser()
    ap.add_argument('--root')
    a = ap.parse_args()
    lpc = json.load(open(DATA, encoding='utf-8'))
    SS = (a.root or os.path.join(ROOT, lpc.get('root', 'assets_local/lpc'))).rstrip('/\\') + '/'
    need = sorted({f for l in lpc['layers'].values() for b in l['paths'].values() for f in b.values() if not f.startswith(('own/', 'gen/'))} | set(lpc.get('own_sources', [])))
    miss = [f for f in need if not os.path.isfile(SS + f)]
    if miss:
        print(f'{len(miss)} LPC sheets are not in {SS} (python tools/game_2d/lpc_fetch.py), e.g. {miss[0]}')
        return 1
    for g in (gen_heads, gen_cyclops, gen_bull, gen_satyr, gen_horse, gen_clothes, gen_tools):
        g()
    own = sorted({f for l in lpc['layers'].values() for b in l['paths'].values() for f in b.values() if f.startswith('own/')})
    left = [f for f in own if not os.path.isfile(SS + f)]
    print(f'{len(own) - len(left)} own sheets in {SS}own' + (f'; NOT drawn: {left[:5]}' if left else ''))
    return 1 if left else 0


if __name__ == '__main__':
    sys.exit(main())
