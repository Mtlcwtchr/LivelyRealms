# LR-193: cut codex UI sheets (raw/<theme>_frame.png, raw/<theme>_widgets.png) into art-pixel pieces.
#   python slice.py <theme> [...]   -> out/<theme>/frame.png + parts/*.png + <theme>.json (9-slice and widget rects)
# A sheet is drawn at ~6-8 screen px an art pixel on magenta; we find that pixel size, take the mode
# colour of each block (back to art pixels), drop magenta to alpha, then
#  - frame: the frame's box, its border by the panel colour, the repeating period of each side band
#    (so an edge tiles), the corners as what lies before the repeat starts -> a 9-slice;
#  - widgets: the 12 pieces as the connected blobs of the 4x3 cells, each cropped to its art.
import json, os, sys
import numpy as np
from PIL import Image
from scipy import ndimage

HERE = os.path.dirname(os.path.abspath(__file__))
WIDGETS = ["button", "button_lit", "banner", "divider", "slot", "portrait", "bar", "close",
           "flourish", "crest", "arrows", "band"]


def magenta(a):
    r, g, b = (a[..., i].astype(int) for i in range(3))
    return (r > 170) & (b > 170) & (g < 110) & (abs(r - b) < 90)


def pixel_size(a, lo=3, hi=14):
    """the art pixel in image px: the k whose block-mode rebuild is closest to the image"""
    best, bk = None, lo
    small = a[: a.shape[0] // 2, : a.shape[1] // 2].astype(int)   # a quarter is plenty
    for k in range(lo, hi + 1):
        for off in (0, k // 2):
            s = small[off:, off:]
            h, w = s.shape[0] // k * k, s.shape[1] // k * k
            b = s[:h, :w].reshape(h // k, k, w // k, k, 3)
            m = np.median(b, axis=(1, 3))
            err = np.abs(b - m[:, None, :, None, :]).mean()
            if best is None or err < best[0]:
                best = (err, k, off)
    # second pass: largest k whose error is close to the minimum (k and 2k both fit a 2k grid)
    base = best[0]
    for k in range(hi, lo - 1, -1):
        for off in range(0, k):
            s = small[off:, off:]
            h, w = s.shape[0] // k * k, s.shape[1] // k * k
            b = s[:h, :w].reshape(h // k, k, w // k, k, 3)
            m = np.median(b, axis=(1, 3))
            err = np.abs(b - m[:, None, :, None, :]).mean()
            if err <= base * 1.15 + 1.0:
                return k, off
    return best[1], best[2]


def to_art(img):
    a = np.asarray(img.convert("RGB"))
    k, off = pixel_size(a)
    a2 = a[off:, off:]
    h, w = a2.shape[0] // k, a2.shape[1] // k
    b = a2[: h * k, : w * k].reshape(h, k, w, k, 3).transpose(0, 2, 1, 3, 4).reshape(h, w, k * k, 3)
    # the mode of the block's colours (quantised to 8 levels so noise does not split it), then its mean
    q = (b // 16).astype(np.int32)
    key = q[..., 0] * 256 + q[..., 1] * 16 + q[..., 2]
    out = np.zeros((h, w, 4), np.uint8)
    for y in range(h):
        for x in range(w):
            kk = key[y, x]
            vals, cnt = np.unique(kk, return_counts=True)
            m = vals[cnt.argmax()]
            out[y, x, :3] = b[y, x][kk == m].mean(axis=0)
            out[y, x, 3] = 255
    out[magenta(out), 3] = 0
    # edge pixels half magenta (the soft rim the generator leaves) go too
    pink = (out[..., 0].astype(int) > 150) & (out[..., 2].astype(int) > 120) & (out[..., 1].astype(int) < 120)
    out[pink, 3] = 0
    return out, k


def crop(a):
    ys, xs = np.nonzero(a[..., 3])
    return a[ys.min(): ys.max() + 1, xs.min(): xs.max() + 1] if len(ys) else a


def close(c1, c2, tol=40):
    return np.abs(c1[..., :3].astype(int) - c2[..., :3].astype(int)).sum(-1) <= tol


def period(strip, lo=3):
    """the repeating period along axis 1 of a band (rows x cols x 4): least mismatch in its middle half"""
    n = strip.shape[1]
    a, b = n // 4, 3 * n // 4
    best = (1e9, None)
    for p in range(lo, max(lo + 1, (b - a) // 2)):
        d = np.abs(strip[:, a:b - p, :3].astype(int) - strip[:, a + p:b, :3].astype(int)).mean()
        if d < best[0] - 0.5:
            best = (d, p)
    return best[1], best[0]


def frame9(a):
    a = crop(a)
    H, W = a.shape[:2]
    cy, cx = H // 2, W // 2
    panel = np.median(a[cy - H // 8: cy + H // 8, cx - W // 8: cx + W // 8, :3].reshape(-1, 3), axis=0).astype(np.uint8)
    # the border: from each side inwards along the middle line until the panel colour holds for 4 px
    def depth(line):
        # near the panel colour (its texture lines may differ more: 5 of 6 suffice)
        ok = close(line, panel[None], 60)
        for i in range(len(line) - 6):
            if ok[i: i + 6].sum() >= 5 and ok[i]:
                return i
        return len(line) // 4
    top = max(depth(a[:, x]) for x in range(cx - 3, cx + 4))
    bot = max(depth(a[::-1, x]) for x in range(cx - 3, cx + 4))
    lef = max(depth(a[y, :]) for y in range(cy - 3, cy + 4))
    rig = max(depth(a[y, ::-1]) for y in range(cy - 3, cy + 4))
    # the period of the top band, and where the corner stops (the band repeats from there on)
    band = a[:top]
    p, err = period(band)
    def corner_len(strip, p):
        n = strip.shape[1]
        d = np.abs(strip[:, : n - p, :3].astype(int) - strip[:, p:, :3].astype(int)).mean(axis=(0, 2))
        thr = max(12.0, err * 2.5)
        # from the middle outwards: the first column (from the left) after which all repeat
        i = n // 2
        while i > 0 and d[i - 1] <= thr:
            i -= 1
        return i
    # a side read far thinner than the others ran into a dark line of the band: take the widest
    big = max(top, bot, lef, rig)
    top, bot, lef, rig = (v if v >= 0.6 * big else big for v in (top, bot, lef, rig))
    # the corners stand out of the band: the columns (rows) from the ends whose art starts
    # above (left of) where the band's starts
    def stick(alpha):   # alpha: rows x cols, the side along axis 1, outside at row 0
        first = np.where(alpha.any(0), alpha.argmax(0), alpha.shape[0])
        n = len(first)
        mid = np.median(first[n // 3: 2 * n // 3])
        def run(f):
            # the last column of the first third whose art starts above the band (+1); a gap of
            # band-high columns between the corner and the band does not end it early
            hit = np.nonzero(f[: n // 3] < mid - 1)[0]
            return int(hit.max()) + 1 if len(hit) else 0
        return run(first), run(first[::-1])
    al = a[..., 3] > 0
    c = max(stick(al)[0], stick(al)[1], stick(al[::-1])[0], stick(al[::-1])[1],
            stick(al.T)[0], stick(al.T)[1], stick(al.T[::-1])[0], stick(al.T[::-1])[1])
    c += 3   # the chamfer of the corner's far side reaches down to the band
    if c < max(top, lef) + 2:   # no standing-out corner: corner = the band and a bit
        c = int(max(top, lef) * 1.25)
    pv, errv = period(a[:, :lef].transpose(1, 0, 2))
    # the edge tiles: one period from the middle of each side
    mx, my = W // 2 - p // 2, H // 2 - pv // 2
    parts = {
        "tl": a[:c, :c], "tr": a[:c, W - c:], "bl": a[H - c:, :c], "br": a[H - c:, W - c:],
        "t": a[:top, mx: mx + p], "b": a[H - bot:, mx: mx + p],
        "l": a[my: my + pv, :lef], "r": a[my: my + pv, W - rig:],
        "fill": a[c: H - c, c: W - c],
    }
    meta = dict(corner=c, top=top, bottom=bot, left=lef, right=rig, period_h=p, period_v=pv,
                band_err=round(float(err), 1), panel="#%02x%02x%02x" % tuple(panel), size=[W, H])
    return a, parts, meta


def widgets(a):
    mask = a[..., 3] > 0
    mask = ndimage.binary_closing(mask, iterations=2)
    lab, n = ndimage.label(mask)
    objs = ndimage.find_objects(lab)
    H, W = a.shape[:2]
    cells = {}
    for i, sl in enumerate(objs):
        h, w = sl[0].stop - sl[0].start, sl[1].stop - sl[1].start
        if h * w < 24:
            continue
        cy, cx = (sl[0].start + sl[0].stop) / 2, (sl[1].start + sl[1].stop) / 2
        cell = int(cy * 3 / H) * 4 + int(cx * 4 / W)
        cells.setdefault(cell, []).append(sl)
    out = {}
    for cell, sls in cells.items():
        y0 = min(s[0].start for s in sls); y1 = max(s[0].stop for s in sls)
        x0 = min(s[1].start for s in sls); x1 = max(s[1].stop for s in sls)
        if cell < len(WIDGETS):
            out[WIDGETS[cell]] = a[y0:y1, x0:x1]
    return out


def save(a, path):
    Image.fromarray(a, "RGBA").save(path)


def main(theme):
    od = os.path.join(HERE, "out", theme)
    os.makedirs(os.path.join(od, "parts"), exist_ok=True)
    meta = {"theme": theme}
    fp = os.path.join(HERE, "raw", f"{theme}_frame.png")
    if os.path.exists(fp):
        a, k = to_art(Image.open(fp))
        a, parts, m = frame9(a)
        m["art_px"] = k
        meta["frame"] = m
        save(a, os.path.join(od, "frame.png"))
        for n, p in parts.items():
            save(np.ascontiguousarray(p), os.path.join(od, "parts", f"frame_{n}.png"))
    wp = os.path.join(HERE, "raw", f"{theme}_widgets.png")
    if os.path.exists(wp):
        a, k = to_art(Image.open(wp))
        ws = widgets(a)
        meta["widgets"] = {n: list(p.shape[1::-1]) for n, p in ws.items()}
        meta["widgets_art_px"] = k
        for n, p in ws.items():
            save(np.ascontiguousarray(p), os.path.join(od, "parts", f"w_{n}.png"))
    with open(os.path.join(od, f"{theme}.json"), "w", encoding="utf-8") as f:
        json.dump(meta, f, ensure_ascii=False, indent=1)
    print(theme, json.dumps(meta, ensure_ascii=False))


if __name__ == "__main__":
    for t in sys.argv[1:]:
        main(t)
