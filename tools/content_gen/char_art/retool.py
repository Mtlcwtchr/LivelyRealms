"""LR-183: a codex tool re-seated in our hand in every frame (the user, 04.12: "нормальное позиционирование и подкрутка
инструментов в руке"). Codex draws the item in its own arm pose, so the item floats off our LPC arm. Here the item is taken
once per direction (codex's standing frame of that row), its handle axis and grip found, and it is rotated and moved so the
grip sits in our hand (lpc_own.hands, from the LPC bracers) at an angle from the pose: carried at walk, along / across the
forearm at work. Rotation goes through a 8x EPX upscale so the pixel art stays clean."""
import math
import numpy as np

F = 64
# how the item is carried and where it is held (fraction of its length from the handle end)
UPRIGHT = {'spear': 0, 'staff': 0, 'stick': 0, 'bow': 0, 'rod': 25, 'fork': 0, 'spade': 0, 'torch': 0}
THRUST = {'spear', 'fork', 'spade', 'staff', 'stick', 'rod'}          # at work along the forearm, not across
GRIP = {'spear': .38, 'staff': .4, 'stick': .25, 'bow': .5, 'rod': .08, 'fork': .35, 'spade': .3, 'torch': .15,
        'axe': .08, 'hammer': .08, 'pick': .08, 'sickle': .12, 'knife': .12, 'sword': .1, 'saw': .1, 'needle': .3,
        'spindle': .5}
HANG = {'bread', 'basket', 'bucket'}                                   # hangs from the hand, not rotated


def rot(dx, dy, deg):
    a = math.radians(deg)
    return dx * math.cos(a) - dy * math.sin(a), dx * math.sin(a) + dy * math.cos(a)


def epx(a):
    """Scale2x of an RGBA array (keeps the palette, rounds the steps)."""
    h, w, _ = a.shape
    P = np.pad(a, ((1, 1), (1, 1), (0, 0)), mode='edge')
    A, B, C, D = P[:-2, 1:-1], P[1:-1, :-2], P[1:-1, 2:], P[2:, 1:-1]   # up, left, right, down
    E = a
    eq = lambda x, y: (x == y).all(-1)
    o = np.zeros((h * 2, w * 2, 4), a.dtype)
    c1 = eq(B, A) & ~eq(A, C) & ~eq(B, D)
    c2 = eq(A, C) & ~eq(A, B) & ~eq(C, D)
    c3 = eq(D, B) & ~eq(B, A) & ~eq(D, C)
    c4 = eq(C, D) & ~eq(C, A) & ~eq(D, B)
    o[0::2, 0::2] = np.where(c1[..., None], A, E)
    o[0::2, 1::2] = np.where(c2[..., None], C, E)
    o[1::2, 0::2] = np.where(c3[..., None], B, E)
    o[1::2, 1::2] = np.where(c4[..., None], D, E)
    return o


CARRY_NECK = {'axe', 'hammer', 'pick'}      # walking: held by the neck under the head, the handle trailing down


def axis(spr, tool, fr=None):
    """-> (grip x, y, head direction ux, uy, length) of the item in a 64x64 RGBA frame, or None."""
    on = spr[..., 3] > 0
    ys, xs = np.nonzero(on)
    if len(xs) < 4: return None
    if tool in HANG:
        top = ys.min()
        return float(xs[ys <= top + 1].mean()), float(top), 0.0, 1.0, float(ys.max() - top)
    P = np.stack([xs, ys], 1).astype(float); c = P.mean(0)
    w, v = np.linalg.eigh(np.cov((P - c).T))
    e = v[:, -1]
    p = (P - c) @ e
    lo, hi = p.min(), p.max(); L = hi - lo
    nlo = (p < lo + 0.22 * L).sum(); nhi = (p > hi - 0.22 * L).sum()
    if tool == 'bow': handle_lo = True
    else: handle_lo = nlo <= nhi                       # the thin end is the handle
    fr = GRIP.get(tool, .15) if fr is None else fr
    pg = lo + fr * L if handle_lo else hi - fr * L
    u = e if handle_lo else -e
    near = np.abs(p - pg) < 1.6
    g = P[near].mean(0) if near.any() else c + e * pg
    return float(g[0]), float(g[1]), float(u[0]), float(u[1]), float(L)


def target(tool, anim, d, hand):
    """The direction the item points (from the grip to the head) in this frame."""
    hx, hy, ax, ay = hand
    face = -1 if d == 'W' else 1
    if tool in HANG: return 0.0, 1.0
    if anim == 'walk':
        if tool in UPRIGHT: return rot(0, -1, UPRIGHT[tool] * face)
        if tool in CARRY_NECK: return rot(0, -1, 8 * face)
        return rot(0, 1, -35 * face)                       # hangs forward-down from the hand
    if tool in UPRIGHT and tool in THRUST and ay < 0.3: return ax, ay
    c1, c2 = rot(ax, ay, -70), rot(ax, ay, 70)
    return c1 if c1[1] < c2[1] else c2                     # across the forearm, head up


def place(spr, g, u, hand, t, S8=None):
    """The item sprite moved (and turned) so its grip g sits at the hand, pointing along t. -> 64x64 RGBA."""
    gx, gy = g; hx, hy = hand[0], hand[1]
    ang = math.degrees(math.atan2(t[1], t[0]) - math.atan2(u[1], u[0]))
    ang = (ang + 180) % 360 - 180
    out = np.zeros((F, F, 4), np.uint8)
    if abs(ang) < 9:                                    # near enough: move only, keep codex's pixels
        dx, dy = int(round(hx - gx)), int(round(hy - gy))
        ys, xs = np.nonzero(spr[..., 3] > 0)
        ty, tx = ys + dy, xs + dx
        ok = (ty >= 0) & (ty < F) & (tx >= 0) & (tx < F)
        out[ty[ok], tx[ok]] = spr[ys[ok], xs[ok]]
        return out
    if S8 is None: S8 = epx(epx(epx(spr)))
    a = math.radians(-ang); ca, sa = math.cos(a), math.sin(a)
    yy, xx = np.mgrid[0:F, 0:F]
    rx, ry = xx + .5 - hx, yy + .5 - hy                  # from the hand
    sx = gx + rx * ca - ry * sa; sy = gy + rx * sa + ry * ca   # back into the item sprite
    ix, iy = np.floor(sx * 8).astype(int), np.floor(sy * 8).astype(int)
    ok = (ix >= 0) & (ix < F * 8) & (iy >= 0) & (iy < F * 8)
    out[ok] = S8[iy[ok], ix[ok]]
    return out


def label(m):
    lab = np.zeros(m.shape, np.int32); n = 0
    for y0, x0 in zip(*np.nonzero(m)):
        if lab[y0, x0]: continue
        n += 1; st = [(y0, x0)]; lab[y0, x0] = n
        while st:
            y, x = st.pop()
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    q, r = y + dy, x + dx
                    if 0 <= q < m.shape[0] and 0 <= r < m.shape[1] and m[q, r] and not lab[q, r]: lab[q, r] = n; st.append((q, r))
    return lab, n


def item(fr):
    """The item in one codex frame: its biggest piece plus pieces within 4 px (a hand splits a handle)."""
    on = fr[..., 3] > 0
    lab, n = label(on)
    if not n: return fr * 0, 0
    sizes = [(lab == i).sum() for i in range(1, n + 1)]
    b = int(np.argmax(sizes)) + 1
    keep = lab == b
    near = keep.copy()
    for _ in range(4):
        o = near.copy(); o[1:] |= near[:-1]; o[:-1] |= near[1:]; o[:, 1:] |= near[:, :-1]; o[:, :-1] |= near[:, 1:]; near = o
    for i in range(1, n + 1):
        if i != b and (near & (lab == i)).any(): keep |= lab == i
    out = fr.copy(); out[~keep] = 0
    return out, int(keep.sum())


def retool(frames, tool, H, anims=(('walk', 9), ('slash', 6))):
    """frames: codex's frames in our layout (4 rows N W S E x k cols, item pixels only; the best-drawn one per row is
    the item's picture). H: {anim: lpc_own.hands(...)}. -> (LPC walk sheet 4x9, LPC slash sheet 4x6), RGBA."""
    outs = {}
    if tool in HANG:                                   # hung things: each row's own standing picture, not turned
        pics = {d: item(frames[r * F:(r + 1) * F, 0:F])[0] for r, d in enumerate('NWSE')}
    else:
        # the item's picture: codex hides parts of it behind the body in most frames, so the longest whole one of all
        # rows (in profile in every view), and its mirror; per frame the one whose blade / head faces forward
        best, bl = None, -1
        cands = []
        for r in range(4):
            for c in range(frames.shape[1] // F):
                it, n = item(frames[r * F:(r + 1) * F, c * F:(c + 1) * F])
                if n < 12: continue
                ax_ = axis(it, tool)
                if ax_: cands.append((ax_[4], n, it))
        if cands:
            mx = max(n for _, n, _ in cands)
            L_, n_, best = max((c for c in cands if c[1] >= 0.5 * mx), key=lambda c: (c[0], c[1]))
    for anim, n in anims:
        sheet = np.zeros((4 * F, n * F, 4), np.uint8)
        for r, d in enumerate('NWSE'):
            face = -1 if d == 'W' else 1
            if tool in HANG:
                spr = pics[d]; versions = [spr] if spr is not None else []
            else:
                versions = [best, best[:, ::-1].copy()] if best is not None else []
            prepared = []
            for spr in versions:
                ax_ = axis(spr, tool, .72 if anim == 'walk' and tool in CARRY_NECK else None)
                if ax_ is None: continue
                gx, gy, ux, uy, L = ax_
                ys, xs = np.nonzero(spr[..., 3] > 0)
                side = np.sign(((xs - gx) * -uy + (ys - gy) * ux).mean()) or 1.0   # which side of the shaft the mass is
                prepared.append((spr, (gx, gy), (ux, uy), side, epx(epx(epx(spr)))))
            if not prepared: continue
            for c in range(n):
                h = H[anim].get((d, c))
                if h is None: continue
                t = target(tool, anim, d, h)
                nx = -t[1]                                   # the shaft's normal (x part) once turned to t
                pick = max(prepared, key=lambda p: p[3] * nx * face)
                spr, g, u, _, S8 = pick
                sheet[r * F:(r + 1) * F, c * F:(c + 1) * F] = place(spr, g, u, h, t, S8)
        outs[anim] = sheet
    return outs['walk'], outs['slash']


def far_mask(H, anims=(('walk', 9), ('slash', 6))):
    """Frames where the hand is the far one (behind the body in a side view): {anim: bool (4F, nF)} for a bg layer."""
    out = {}
    for anim, n in anims:
        m = np.zeros((4 * F, n * F), bool)
        for r, d in enumerate('NWSE'):
            for c in range(n):
                h = H[anim].get((d, c))
                if h is None: continue
                if (d == 'E' and h[0] < 30) or (d == 'W' and h[0] > 33):
                    m[r * F:(r + 1) * F, c * F:(c + 1) * F] = True
        out[anim] = m
    return np.concatenate([out['walk'], out['slash']], 1)
