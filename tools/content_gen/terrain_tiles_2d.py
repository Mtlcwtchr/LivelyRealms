# LR-178: the ground tiles of the 2D client redrawn as pixel art: clusters of three tones with
# a darker outline instead of single-pixel noise (grass tufts, stones with a lit top and a
# dark foot, snow drifts, sand ripples, pebbles). Every tile wraps (seamless in a field), two
# or more variants per ground. Letters of the shared palette (sprites_2d_src.PAL).
# Used by gen_sprites_2d.py; the edges between grounds are cut from these tiles in the client
# (map2d.json "blend").
import random

N = 16


def grid(base):
    return [[base] * N for _ in range(N)]


def put(g, x, y, c):
    g[y % N][x % N] = c


def rows(g):
    return ["".join(r) for r in g]


def dither(g, r, c, n):
    for _ in range(n):
        put(g, r.randrange(N), r.randrange(N), c)


def tufts(g, r, n, light, dark, flower=None, flowers=0):
    """grass blades: a light 'v' or 'Y' of 2-3 px with a dark root under it"""
    shapes = [[(0, 0), (2, 0), (1, 1)], [(0, 0), (1, 1), (1, 0)], [(1, 0), (0, 1), (2, 1), (1, 2)], [(0, 1), (1, 0), (2, 1)]]
    for _ in range(n):
        x, y = r.randrange(N), r.randrange(N)
        sh = r.choice(shapes)
        for dx, dy in sh:
            put(g, x + dx, y + dy, light)
        bx = x + max(dx for dx, _ in sh) // 2
        by = y + max(dy for _, dy in sh) + 1
        put(g, bx, by, dark)
    for _ in range(flowers):
        put(g, r.randrange(N), r.randrange(N), flower)


def patches(g, r, n, c, rmin=1.5, rmax=3.0):
    """soft blobs of a second tone (wrapping)"""
    for _ in range(n):
        cx, cy, rad = r.uniform(0, N), r.uniform(0, N), r.uniform(rmin, rmax)
        for y in range(N):
            for x in range(N):
                ddx = min(abs(x - cx), N - abs(x - cx))
                ddy = min(abs(y - cy), N - abs(y - cy))
                if ddx * ddx + ddy * ddy * 1.4 < rad * rad:
                    g[y][x] = c


def stones(g, r, n, light, mid, dark, outline, smin=2, smax=4):
    """stones: an oval, lit top-left, shaded bottom-right, outlined at the foot"""
    for _ in range(n):
        x0, y0 = r.randrange(N), r.randrange(N)
        w, h = r.randint(smin, smax), r.randint(max(1, smin - 1), max(1, smax - 1))
        cells = []
        for y in range(h + 1):
            for x in range(w + 1):
                u, v = (x - w / 2) / (w / 2 + 0.5), (y - h / 2) / (h / 2 + 0.5)
                if u * u + v * v <= 1.0:
                    cells.append((x, y, u, v))
        cs = {(x, y) for x, y, _, _ in cells}
        for x, y, u, v in cells:
            c = light if u + v < -0.5 else dark if u + v > 0.55 else mid
            if (x, y + 1) not in cs or (x + 1, y) not in cs and v > 0:
                c = outline
            put(g, x0 + x, y0 + y, c)


def lines(g, r, n, c, length=(3, 6), wave=True):
    """ripples / drift lines: short wavy horizontal strokes"""
    for _ in range(n):
        x, y = r.randrange(N), r.randrange(N)
        for k in range(r.randint(*length)):
            put(g, x + k, y + (1 if wave and (k // 2) % 2 else 0), c)


def make():
    T = {}

    def grass(seed, base='G', light='l', dark='D', deep='K', flowers=0):
        r = random.Random(seed)
        g = grid(base)
        patches(g, r, 3, dark, 1.2, 2.4)
        dither(g, r, deep, 6)
        tufts(g, r, 9, light, deep if dark == base else dark, 'y', flowers)
        return rows(g)

    T['tl_grass'] = grass(101)
    T['tl_grass2'] = grass(102, flowers=2)
    T['tl_forest'] = grass(103, base='D', light='G', dark='K', deep='K')

    def rock(seed, moss=0):
        r = random.Random(seed)
        g = grid('W')
        patches(g, r, 3, 'M', 1.5, 3.0)
        dither(g, r, 'g', 8)
        stones(g, r, 5, 'm', 'g', 'M', 'x', 2, 4)
        for _ in range(2):   # cracks
            x, y = r.randrange(N), r.randrange(N)
            for k in range(r.randint(2, 4)):
                put(g, x + k // 2, y + k, 'x')
        dither(g, r, 'G', moss)
        return rows(g)

    T['tl_rock'] = rock(111)
    T['tl_rock2'] = rock(112, moss=4)

    def snow(seed):
        r = random.Random(seed)
        g = grid('w')
        patches(g, r, 2, 'm', 1.2, 2.2)
        lines(g, r, 5, 'm', (3, 6))
        dither(g, r, 'U', 3)
        stones(g, r, 1, 'w', 'm', 'W', 'M', 2, 3)
        return rows(g)

    T['tl_snow'] = snow(121)

    def dirt(seed):
        r = random.Random(seed)
        g = grid('e')
        patches(g, r, 3, 'E', 1.2, 2.5)
        stones(g, r, 4, 't', 'e', 'E', 'P', 1, 2)
        dither(g, r, 'E', 8)
        return rows(g)

    T['tl_dirt'] = dirt(131)

    def sand(seed):
        r = random.Random(seed)
        g = grid('t')
        lines(g, r, 7, 'T', (3, 6))
        dither(g, r, 'H', 6)
        dither(g, r, 'w', 3)
        stones(g, r, 1, 'g', 'W', 'M', 'x', 1, 2)
        return rows(g)

    T['tl_sand'] = sand(141)
    return T


TERRAIN = make()
