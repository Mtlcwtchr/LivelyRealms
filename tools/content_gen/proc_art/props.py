"""LR-246: procedural props (furniture, pottery) in the south 3/4 view, 32 px/m.

- lathe: vessels from a profile curve (radius by height), cylinder normals, ornament bands wrapped
  around the body in cylinder coordinates, mouth ellipse, optional loop handles;
- box: chests/crates/tables/benches from boxes: top face foreshortened, front face, planks, bands, legs.
Shading = Lambert with the shared top-left light, quantised to hue-shifted ramps, coloured outline.
"""
from __future__ import annotations

import numpy as np

from materials import PATTERNS
from pa import fbm, lambert, outline, quantize, ramp_from, rng, seed_of, value_noise


def _interp_profile(prof, n):
    ys = np.array([q[0] for q in prof], float); rs = np.array([q[1] for q in prof], float)
    t = np.linspace(0, 1, n)
    r = np.interp(t, ys, rs)
    k = np.array([1, 2, 3, 2, 1], float); k /= k.sum()  # light smoothing for round shoulders
    rp = np.pad(r, 2, mode="edge")
    return np.convolve(rp, k, "valid")


def lathe(p, seed):
    Hh = p["h"]; Rm = p["r"]  # height and max radius in px
    W = 2 * Rm + 2 * p.get("handle_out", 0) + 4
    pad = 2 + int(np.ceil(max(1.5, p["profile"][0][1] * Rm * 0.32)))
    H = Hh + pad + 2
    cx = W / 2 - 0.5
    prof = _interp_profile(p["profile"], Hh)  # radius fraction for each row from top
    r_px = prof * Rm
    dr = np.gradient(r_px)
    pal = ramp_from(p["ramp"])
    col = np.zeros((H, W, 3), np.uint8); a = np.zeros((H, W), bool)
    vals = np.zeros((H, W)); m_body = np.zeros((H, W), bool)
    grime = fbm(W, H, 3, 3, seed_of(seed, "g"), 3)
    top = pad
    for i in range(Hh):
        y = top + i; r = r_px[i]
        if r < 0.5:
            continue
        xs = np.arange(W)
        nx = (xs - cx) / r
        inside = np.abs(nx) <= 1
        nz = np.sqrt(np.clip(1 - nx * nx, 0, 1))
        n = np.stack([nx, np.full_like(nx, dr[i] * 0.9), nz + 1e-3], 1)
        n /= np.linalg.norm(n, axis=1, keepdims=True)
        s = lambert(n[None], 0.3)[0]
        spec = (s > 0.93) * 0.12
        vals[y, inside] = (s * 0.92 + spec - (grime[y] - 0.5) * 0.15)[inside]
        m_body[y, inside] = True
    # mouth: ellipse at the top row, dark inside, lit rim
    r0 = r_px[0]
    ry = max(1.5, r0 * 0.32)
    yy, xx = np.mgrid[0:H, 0:W].astype(float)
    ell = ((xx - cx) / max(r0, 1)) ** 2 + ((yy - top) / ry) ** 2
    mouth_in = ell <= 0.72
    mouth_rim = (ell <= 1.0) & ~mouth_in
    vals[mouth_rim] = 0.95; m_body |= mouth_rim
    vals[mouth_in] = 0.04 + 0.12 * ((yy[mouth_in] - top) / ry > 0.2); m_body |= mouth_in
    img_v = quantize(vals, pal, 0.55)
    col[m_body] = img_v[m_body]; a |= m_body
    # ornament bands in cylinder coordinates
    for b in p.get("bands", []):
        y0 = top + int(b["y"] * Hh); bh = b.get("h", 5)
        bpal = ramp_from(b.get("ramp", p["ramp"]))
        unit = b.get("unit", 8)
        for yb in range(bh):
            y = y0 + yb; r = r_px[min(Hh - 1, y - top)]
            for x in range(W):
                nx = (x - cx) / max(r, 1)
                if abs(nx) > 0.97:
                    continue
                u = (np.arcsin(nx) / np.pi + 0.5) * (np.pi * r) / unit  # arc length in pattern units
                if b["pattern"] == "stripe":
                    on = True
                else:
                    pm = PATTERNS[b["pattern"]](unit * 4, max(3, bh), unit)
                    on = pm[yb % pm.shape[0], int(u * unit) % pm.shape[1]]
                if on:
                    shade = vals[y, x]
                    col[y, x] = bpal[int(np.clip(shade * (len(bpal) - 1) * b.get("ink", 0.45), 0, len(bpal) - 1))]
    # handles: loops from neck to shoulder on both sides
    for hd in p.get("handles", []):
        ya = top + int(hd["from"] * Hh); yb = top + int(hd["to"] * Hh)
        out = hd.get("out", 4); th = hd.get("w", 2)
        for side in (-1, 1):
            for k in range(0, 41):
                t = k / 40
                y = ya + (yb - ya) * t
                ra = r_px[min(Hh - 1, int(y - top))]
                bulge = np.sin(t * np.pi) * out
                x = cx + side * (ra + bulge - 1)
                for d in range(th):
                    xi = int(round(x + side * d)); yi = int(round(y))
                    if 0 <= xi < W and 0 <= yi < H and not m_body[yi, xi]:
                        lit = 0.75 if side < 0 else 0.45
                        col[yi, xi] = pal[int(lit * (len(pal) - 1)) - d]
                        a[yi, xi] = True
    img = np.dstack([col, np.where(a, 255, 0).astype(np.uint8)])
    return outline(img, pal[0], 0.0)


def _face(vals, mask, x0, y0, w, h, v):
    vals[y0:y0 + h, x0:x0 + w] = v
    mask[y0:y0 + h, x0:x0 + w] = True


def box(p, seed):
    """Chest / table / bench. w,d,h in px (d = depth on screen, foreshortened 0.5)."""
    r = rng(seed, "box")
    w, d, h = p["w"], p["d"], p["h"]
    dd = max(2, int(d * 0.5))
    W = w + 4; H = h + dd + 4
    vals = np.zeros((H, W)); m = np.zeros((H, W), bool); reg = np.zeros((H, W), int)
    x0 = 2; ytop = 2
    grain_h = value_noise(W, H, 4, 18, seed_of(seed, "gh"))
    grain_v = value_noise(W, H, 18, 4, seed_of(seed, "gv"))
    legs = p.get("legs", 0)
    top_t = p.get("top_t", h if not legs else 3)  # slab thickness for tables
    # top face
    tv = 0.78 + (grain_h[ytop:ytop + dd, x0:x0 + w] - 0.5) * 0.25
    _face(vals, m, x0, ytop, w, dd, tv)
    reg[ytop:ytop + dd, x0:x0 + w] = 1
    # top planks run left-right; seams
    np_top = p.get("top_planks", 0)
    for k in range(1, np_top):
        vals[ytop + int(k * dd / np_top), x0:x0 + w] = 0.45
    # front face
    yf = ytop + dd
    fh = top_t
    fv = 0.5 + (grain_h[yf:yf + fh, x0:x0 + w] - 0.5) * 0.25
    _face(vals, m, x0, yf, w, fh, fv)
    reg[yf:yf + fh, x0:x0 + w] = 2
    vals[yf, x0:x0 + w] = 0.62  # front top edge catches light
    if p.get("lid"):
        yl = yf + int(p["lid"] * fh)
        vals[yl, x0:x0 + w] = 0.08; vals[yl + 1, x0:x0 + w] = 0.7
    for k in range(1, p.get("front_planks", 0)):
        vals[yf + int(k * fh / p["front_planks"]), x0:x0 + w] = 0.3
    # legs (tables, benches, stools)
    if legs:
        lw = p.get("leg_w", 3); lh = h - top_t
        for lx in (x0 + 1, x0 + w - 1 - lw):
            _face(vals, m, lx, yf + fh, lw, lh, 0.45)
            vals[yf + fh:yf + fh + lh, lx] = 0.6
            reg[yf + fh:yf + fh + lh, lx:lx + lw] = 2
        # back legs: visible between, shorter by the depth, darker
        for lx in (x0 + 3 + lw, x0 + w - 3 - 2 * lw):
            yb = yf + fh; lhb = lh - dd
            if lhb > 0:
                sel = ~m[yb:yb + lhb, lx:lx + lw]
                vals[yb:yb + lhb, lx:lx + lw][sel] = 0.2
                m[yb:yb + lhb, lx:lx + lw] = True
        if p.get("stretcher"):
            ys = yf + fh + int(lh * 0.65)
            vals[ys:ys + 2, x0 + 1:x0 + w - 1] = np.where(m[ys:ys + 2, x0 + 1:x0 + w - 1], vals[ys:ys + 2, x0 + 1:x0 + w - 1], 0.35)
            m[ys:ys + 2, x0 + 1:x0 + w - 1] = True
    pal = ramp_from(p["ramp"])
    q = quantize(vals, pal, 0.5)
    col = np.zeros((H, W, 3), np.uint8); col[m] = q[m]
    # metal bands / lock / painted motif on the front face
    if "bands" in p:
        bpal = ramp_from(p["bands"]["ramp"])
        for bx in p["bands"]["x"]:
            xx = x0 + int(bx * w)
            for y in range(ytop, yf + fh):
                for dx in range(p["bands"].get("w", 2)):
                    if m[y, xx + dx]:
                        col[y, xx + dx] = bpal[(4 if y < yf else 2) - dx]
        if p["bands"].get("lock"):
            lx = x0 + w // 2 - 1
            col[yf + 1:yf + 4, lx:lx + 3] = bpal[3]
            col[yf + 2, lx + 1] = bpal[0]
    if "motif" in p:
        mo = p["motif"]
        mpal = ramp_from(mo["ramp"])
        mh = max(3, fh - 4)
        mm = PATTERNS[mo["pattern"]](w - 6, mh, mo.get("unit", 8))
        sub = col[yf + 2:yf + 2 + mh, x0 + 3:x0 + 3 + w - 6]
        sub[mm] = mpal[mo.get("ink", 6)]
    img = np.dstack([col, np.where(m, 255, 0).astype(np.uint8)])
    return outline(img, pal[0], 0.0)


PROPS = {"lathe": lathe, "box": box}
