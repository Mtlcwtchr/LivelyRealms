"""LR-246: procedural quadrupeds from primitives (no image model).

An animal = data (recipes/animals.json): body ellipse, legs as two capsules with a walk cycle,
neck + head + snout, ears, horns, tail, coat ramps and patterns. Each primitive gets a sphere-like
normal (ellipsoid / capsule), Lambert light from the shared top-left, then a hue-shifted ramp per
tone (coat, belly, dark, horn, patch) and a coloured outline. Sheet layout = animals2d.json:
rows N W S E, cols stand, walk 1-4, graze.
"""
from __future__ import annotations

import math

import numpy as np

from pa import LIGHT, fbm, jitter_grid, outline, quantize, ramp_from, rng, seed_of, voronoi

FAR = 0.62  # far-side limbs are darker


class Canvas:
    def __init__(self, F):
        self.F = F
        self.v = np.zeros((F, F)); self.tone = np.full((F, F), -1, int)
        yy, xx = np.mgrid[0:F, 0:F].astype(float)
        self.X = xx + 0.5; self.Y = yy + 0.5

    def _put(self, m, nx, ny, nz, tone, mul):
        d = np.clip(nx * LIGHT[0] + ny * LIGHT[1] + nz * LIGHT[2], 0, 1)
        val = (0.28 + 0.72 * d) * mul
        self.v[m] = val[m]; self.tone[m] = tone

    def ellipse(self, cx, cy, rx, ry, tone, mul=1.0, rot=0.0):
        c, s = math.cos(rot), math.sin(rot)
        dx = self.X - cx; dy = self.Y - cy
        u = (dx * c + dy * s) / max(rx, 0.5); v = (-dx * s + dy * c) / max(ry, 0.5)
        q = u * u + v * v
        m = q <= 1
        nz = np.sqrt(np.clip(1 - q, 0, 1))
        nx = u * c - v * s; ny = u * s + v * c
        self._put(m, nx, ny, nz + 0.25, tone, mul)

    def capsule(self, x0, y0, x1, y1, r0, r1, tone, mul=1.0):
        ax = x1 - x0; ay = y1 - y0; L2 = ax * ax + ay * ay + 1e-9
        t = np.clip(((self.X - x0) * ax + (self.Y - y0) * ay) / L2, 0, 1)
        px = x0 + t * ax; py = y0 + t * ay; r = r0 + (r1 - r0) * t
        dx = self.X - px; dy = self.Y - py
        q = (dx * dx + dy * dy) / np.maximum(r * r, 0.25)
        m = q <= 1
        nz = np.sqrt(np.clip(1 - q, 0, 1))
        self._put(m, dx / np.maximum(r, 0.5), dy / np.maximum(r, 0.5), nz + 0.25, tone, mul)

    def chain(self, pts, radii, tone, mul=1.0):
        for (a, b), (ra, rb) in zip(zip(pts[:-1], pts[1:]), zip(radii[:-1], radii[1:])):
            self.capsule(a[0], a[1], b[0], b[1], ra, rb, tone, mul)


TONES = ["coat", "belly", "dark", "horn", "patch", "mane"]


def _leg(cv, hx, hy, p, ang, knee, mul, s):
    up = p["leg"] * 0.52; lo = p["leg"] * 0.48
    kx = hx + math.sin(ang) * up; ky = hy + math.cos(ang) * up
    a2 = ang - knee
    fx = kx + math.sin(a2) * lo; fy = ky + math.cos(a2) * lo
    cv.capsule(hx, hy, kx, ky, p["leg_w"] * 0.75, p["leg_w"] * 0.5, 0, mul)
    cv.capsule(kx, ky, fx, fy - 1, p["leg_w"] * 0.5, p["leg_w"] * 0.42, 0, mul)
    cv.capsule(fx - 0.5 * s, fy - 1.2, fx + 0.8 * s, fy - 0.6, p["leg_w"] * 0.45, p["leg_w"] * 0.45, 2, mul)


def side(cv, p, foot, k, graze):
    """facing east; k = walk frame 0 (stand) or 1..4"""
    F = cv.F; L = p["len"]; Hb = p["height"]
    bob = 1 if k in (2, 4) else 0
    cx = F / 2 - p.get("shift", 0); hipy = foot - p["leg"] - bob
    cy = hipy - Hb * 0.22
    ph = (k - 1) / 4 * 2 * math.pi if k else None
    A = p.get("stride", 0.45)

    def ang(phase):
        return 0.0 if ph is None else A * math.sin(ph + phase)

    def knee(phase):
        return 0.0 if ph is None else max(0.0, 0.5 * math.sin(ph + phase + 1.2))
    fx = cx + L * 0.33; rx = cx - L * 0.33
    # far legs
    _leg(cv, fx - 1, hipy, p, ang(math.pi), knee(math.pi), FAR, 1)
    _leg(cv, rx - 1, hipy, p, ang(0), -knee(0) * 0.6, FAR, 1)
    # tail (behind body)
    tl = p.get("tail", 6); tw = p.get("tail_w", 1.5)
    ta = math.radians(p.get("tail_angle", 200))
    t0 = (cx - L * 0.48, cy - Hb * 0.25)
    t1 = (t0[0] + math.cos(ta) * tl * 0.6, t0[1] - math.sin(ta) * tl * 0.6)
    t2 = (t1[0] - tl * 0.15, t1[1] + tl * 0.5)
    cv.chain([t0, t1, t2], [tw * 0.6, tw, tw * p.get("tail_tip", 0.8)], 5 if p.get("tail_mane") else 0)
    # body
    cv.ellipse(cx, cy, L / 2, Hb / 2, 0)
    cv.ellipse(cx + L * 0.28, cy + Hb * 0.02, L * 0.24, Hb * 0.5 * p.get("chest", 1.0), 0)  # chest
    cv.ellipse(cx - L * 0.3, cy - Hb * 0.04, L * 0.22, Hb * 0.48 * p.get("rump", 1.0), 0)  # rump
    if p.get("hump"):
        cv.ellipse(cx + L * 0.2, cy - Hb * 0.42, L * 0.2, Hb * 0.25 * p["hump"], 0)
    if "belly" in p:  # belly band, lighter
        m = (cv.tone == 0) & (cv.Y > cy + Hb * 0.18) & (np.abs(cv.X - cx) < L * 0.42)
        cv.tone[m] = 1
    # near legs
    _leg(cv, fx, hipy + 1, p, ang(0), knee(0), 1.0, 1)
    _leg(cv, rx, hipy + 1, p, ang(math.pi), -knee(math.pi) * 0.6, 1.0, 1)
    # neck + head
    na = math.radians(-35 if graze else p.get("neck_angle", 55))
    n0 = (cx + L * 0.4, cy - Hb * 0.15)
    nl = p.get("neck", 6)
    n1 = (n0[0] + math.cos(na) * nl, n0[1] - math.sin(na) * nl)
    cv.capsule(n0[0], n0[1], n1[0], n1[1], Hb * 0.32 * p.get("neck_w", 1.0), p["head_h"] * 0.42, 0)
    if p.get("mane"):
        cv.capsule(n0[0] - 1, n0[1] - Hb * 0.25, n1[0] - 1.5, n1[1] - p["head_h"] * 0.4, 1.5, 1.2, 5)
    hd = math.radians(-70 if graze else p.get("head_angle", -15))
    hl = p["head_len"]; hh = p["head_h"]
    hx = n1[0] + math.cos(hd) * hl * 0.25; hy = n1[1] - math.sin(hd) * hl * 0.25
    sx = n1[0] + math.cos(hd) * hl * 0.85; sy = n1[1] - math.sin(hd) * hl * 0.85
    cv.ellipse(hx, hy, hh * 0.55, hh * 0.5, 0)
    cv.capsule(hx, hy, sx, sy, hh * 0.45, hh * p.get("snout", 0.3), 0)
    cv.ellipse(sx + math.cos(hd) * 0.5, sy - math.sin(hd) * 0.5, max(1, hh * 0.18), max(1, hh * 0.16), 2)  # nose
    # eye
    ex = int(hx + math.cos(hd) * hh * 0.15); ey = int(hy - hh * 0.12)
    if 0 <= ex < F and 0 <= ey < F:
        cv.tone[ey, ex] = 2; cv.v[ey, ex] = 0.05
    # ears
    er = p.get("ear", 2)
    cv.capsule(hx - hh * 0.25, hy - hh * 0.35, hx - hh * 0.55, hy - hh * 0.35 - er * p.get("ear_up", 1.0), er * 0.5, er * 0.3, 0)
    # horns
    if p.get("horns"):
        hr = p["horns"]
        b = (hx - hh * 0.05, hy - hh * 0.45)
        cur = math.radians(p.get("horn_curl", 60))
        pts = [b]; a0 = math.radians(p.get("horn_dir", 100))
        for i in range(1, 4):
            a = a0 + cur * i / 3
            pts.append((pts[-1][0] + math.cos(a) * hr / 3, pts[-1][1] - math.sin(a) * hr / 3))
        cv.chain(pts, [1.3, 1.1, 0.8, 0.5], 3)
    if p.get("antlers"):
        ar = p["antlers"]; b = (hx - hh * 0.1, hy - hh * 0.45)
        top = (b[0] - ar * 0.3, b[1] - ar)
        cv.capsule(b[0], b[1], top[0], top[1], 0.9, 0.6, 3)
        for t in (0.35, 0.65, 0.95):
            mx = b[0] + (top[0] - b[0]) * t; my = b[1] + (top[1] - b[1]) * t
            cv.capsule(mx, my, mx + ar * 0.3, my - ar * 0.22, 0.7, 0.4, 3)


def front(cv, p, foot, k, graze, back=False):
    F = cv.F; Hb = p["height"]; Wb = Hb * p.get("width", 0.8) * 1.35
    cx = F / 2; bob = 1 if k in (2, 4) else 0
    hipy = foot - p["leg"] - bob; cy = hipy - Hb * 0.2
    lift = [0, 0, 0, 0]
    if k:
        lift = [2 if (k == 1) else 0, 2 if k == 3 else 0, 1 if k == 3 else 0, 1 if k == 1 else 0]
    lw = p["leg_w"]
    # far pair (rear legs from the front, front legs from the back): narrower, darker
    for i, sx in enumerate((-1, 1)):
        x = cx + sx * Wb * 0.28
        cv.capsule(x, hipy - 2, x, foot - 1 - lift[2 + i] - 2, lw * 0.6, lw * 0.45, 0, FAR)
        cv.capsule(x, foot - 2 - lift[2 + i] - 2, x, foot - 1 - lift[2 + i] - 2, lw * 0.45, lw * 0.45, 2, FAR)
    if back:
        cv.ellipse(cx, cy - Hb * 0.35, Wb * 0.32, Hb * 0.35, 0, 0.9)  # neck/head behind
        if not graze:
            hy = cy - Hb * 0.55
            cv.ellipse(cx, hy, p["head_h"] * 0.5, p["head_h"] * 0.5, 0, 0.85)
            _ears_horns_front(cv, p, cx, hy)
    cv.ellipse(cx, cy, Wb / 2, Hb / 2 * 1.05, 0)
    if "belly" in p and not back:
        m = (cv.tone == 0) & (cv.Y > cy + Hb * 0.1) & (np.abs(cv.X - cx) < Wb * 0.25)
        cv.tone[m] = 1
    for i, sx in enumerate((-1, 1)):
        x = cx + sx * Wb * 0.3
        cv.capsule(x, hipy - 1, x, foot - 1 - lift[i], lw * 0.75, lw * 0.5, 0)
        cv.capsule(x, foot - 2 - lift[i], x, foot - 1 - lift[i], lw * 0.5, lw * 0.5, 2)
    if back:
        tl = p.get("tail", 6)
        cv.capsule(cx, cy - Hb * 0.3, cx, cy - Hb * 0.3 + tl, p.get("tail_w", 1.5) * 0.7, p.get("tail_w", 1.5), 5 if p.get("tail_mane") else 0)
        return
    hh = p["head_h"]
    hh = hh * 1.25
    hy = cy - Hb * 0.25 if not graze else cy + Hb * 0.3
    if p.get("mane"):
        cv.ellipse(cx, hy + hh * 0.2, hh * 0.45, hh * 0.9, 5)
    cv.ellipse(cx, hy, hh * 0.55, hh * 0.55, 0)
    cv.ellipse(cx, hy + hh * 0.45, hh * 0.38 * (p.get("snout", 0.3) / 0.3) ** 0.5, hh * 0.35, 1 if "belly" in p else 0)
    cv.ellipse(cx, hy + hh * 0.7, max(1, hh * 0.18), max(1, hh * 0.12), 2)
    for sx in (-1, 1):
        ex = int(cx + sx * hh * 0.28); ey = int(hy - hh * 0.05)
        cv.tone[ey, ex] = 2; cv.v[ey, ex] = 0.05
    _ears_horns_front(cv, p, cx, hy)


def _ears_horns_front(cv, p, cx, hy):
    hh = p["head_h"]; er = p.get("ear", 2)
    for sx in (-1, 1):
        cv.capsule(cx + sx * hh * 0.45, hy - hh * 0.3, cx + sx * (hh * 0.6 + er), hy - hh * 0.3 - er * 0.6 * p.get("ear_up", 1.0), er * 0.45, er * 0.3, 0)
        if p.get("horns"):
            hr = p["horns"]
            cv.chain([(cx + sx * hh * 0.25, hy - hh * 0.45), (cx + sx * (hh * 0.25 + hr * 0.35), hy - hh * 0.45 - hr * 0.5),
                      (cx + sx * (hh * 0.25 + hr * 0.5), hy - hh * 0.45 - hr * 0.95)], [1.2, 0.9, 0.5], 3)
        if p.get("antlers"):
            ar = p["antlers"]
            b = (cx + sx * hh * 0.25, hy - hh * 0.45); t = (b[0] + sx * ar * 0.5, b[1] - ar)
            cv.capsule(b[0], b[1], t[0], t[1], 0.9, 0.5, 3)
            cv.capsule((b[0] + t[0]) / 2, (b[1] + t[1]) / 2, (b[0] + t[0]) / 2 - sx * ar * 0.15, (b[1] + t[1]) / 2 - ar * 0.4, 0.6, 0.4, 3)


def render(p, pals, F, foot, seed):
    cols = 6
    out = np.zeros((4 * F, cols * F, 4), np.uint8)
    ramps = {t: ramp_from(p["ramps"][t]) for t in p["ramps"]}
    for t in TONES:
        ramps.setdefault(t, ramps["coat"])
    # coat pattern in body space (same spots every frame): Worley spots
    for row, view in enumerate(("N", "W", "S", "E")):
        for col in range(cols):
            k = col if 1 <= col <= 4 else 0
            graze = col == 5
            cv = Canvas(F)
            if view in ("W", "E"):
                side(cv, p, foot, k, graze)
            else:
                front(cv, p, foot, k, graze, back=(view == "N"))
            if p.get("spots") and view in ("W", "E"):
                r = rng(seed, "spots")
                pts = jitter_grid(F, F, 4, 3, 0.9, r)
                f1, f2, idx = voronoi(F, F, pts)
                sel = r.random(len(pts)) < p["spots"]
                m = (cv.tone == 0) & sel[idx] & (f2 - f1 > 1.2)
                cv.tone[m] = 4
            tex = fbm(F, F, 6, 6, seed_of(seed, view, "fur"), 3)
            v = cv.v * p.get("value", 0.82) + (tex - 0.5) * p.get("fur", 0.12)
            img = np.zeros((F, F, 4), np.uint8)
            for ti, t in enumerate(TONES):
                m = cv.tone == ti
                if m.any():
                    q = quantize(v, ramps[t], 0.45)
                    img[m, :3] = q[m]; img[m, 3] = 255
            img = outline(img, ramps["coat"][0])
            if view == "W":
                img = img[:, ::-1]
            out[row * F:(row + 1) * F, col * F:(col + 1) * F] = img
    return out
