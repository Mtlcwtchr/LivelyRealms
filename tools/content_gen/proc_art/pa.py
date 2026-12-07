"""LR-246: procedural pixel-art core (numpy + Pillow only, fully deterministic).

Techniques, all classic and documented, nothing generative:
- hue-shifted colour ramps (shadows drift to red/violet, lights to yellow, saturation peaks mid-ramp),
  the standard pixel-art palette method (e.g. Slynyrd "Pixelblog: Palettes", Lospec ramp articles);
- tileable value noise + fBm on a periodic lattice (Perlin 1985 / Inigo Quilez "value noise", "fbm");
- periodic Worley/Voronoi cells, F1 and F2-F1 edge distance (Worley 1996, IQ "voronoi edges");
- height-field -> normal -> Lambert shading with a fixed top-left light, quantised to the ramp;
- ordered Bayer dithering between ramp steps (Bayer 1973);
- coloured outline ("selout") from the darkest ramp step, as in hand-made pixel art.
Every function takes an explicit seed; same inputs -> same pixels on every machine.
"""
from __future__ import annotations

import colorsys
import hashlib
import math

import numpy as np

LIGHT = np.array([-0.55, -0.70, 0.75])  # x right, y down, z to viewer: light from top-left-front
LIGHT = LIGHT / np.linalg.norm(LIGHT)

BAYER4 = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], float) + 0.5) / 16.0


def seed_of(*parts) -> int:
    h = hashlib.sha256("|".join(str(p) for p in parts).encode()).digest()
    return int.from_bytes(h[:8], "little")


def rng(*parts) -> np.random.Generator:
    return np.random.default_rng(seed_of(*parts))


# ---------------------------------------------------------------- colour ramps
def hexrgb(s: str):
    s = s.lstrip("#")
    return tuple(int(s[i:i + 2], 16) for i in (0, 2, 4))


def ramp(hue: float, sat: float, n: int = 12, lo: float = 0.14, hi: float = 0.82,
         shift_dark: float = -22.0, shift_light: float = 14.0, sat_dark: float = 0.85,
         sat_light: float = 0.9) -> np.ndarray:
    """Hue-shifted ramp, dark -> light, as uint8 (n,3). hue in degrees."""
    out = []
    for i in range(n):
        t = i / max(1, n - 1)
        L = lo + (hi - lo) * (t ** 0.95)
        h = hue + (shift_dark * (1 - t) ** 1.6 if t < 0.5 else 0) + (shift_light * ((t - 0.5) * 2) ** 1.3 if t > 0.5 else 0)
        s = sat * (sat_dark + (1 - sat_dark) * math.sin(math.pi * min(1.0, t * 1.15))) if t < 0.6 else sat * (1 - (1 - sat_light) * (t - 0.6) / 0.4)
        r, g, b = colorsys.hls_to_rgb((h % 360) / 360.0, L, max(0.0, min(1.0, s)))
        out.append((round(r * 255), round(g * 255), round(b * 255)))
    return np.array(out, np.uint8)


def ramp_from(spec) -> np.ndarray:
    if isinstance(spec, dict):
        return ramp(**spec)
    return np.array([hexrgb(c) for c in spec], np.uint8)


# ---------------------------------------------------------------- noise
def value_noise(w: int, h: int, cells_x: int, cells_y: int, seed: int) -> np.ndarray:
    """Tileable value noise in [0,1]: random lattice cells_x*cells_y wrapped, smoothstep interpolation."""
    g = np.random.default_rng(seed).random((cells_y, cells_x))
    ys = np.arange(h) * cells_y / h
    xs = np.arange(w) * cells_x / w
    y0 = np.floor(ys).astype(int); x0 = np.floor(xs).astype(int)
    fy = ys - y0; fx = xs - x0
    fy = fy * fy * (3 - 2 * fy); fx = fx * fx * (3 - 2 * fx)
    y1 = (y0 + 1) % cells_y; x1 = (x0 + 1) % cells_x
    a = g[y0][:, x0]; b = g[y0][:, x1]; c = g[y1][:, x0]; d = g[y1][:, x1]
    fx = fx[None, :]; fy = fy[:, None]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy


def fbm(w: int, h: int, base_x: int, base_y: int, seed: int, octaves: int = 4, gain: float = 0.5) -> np.ndarray:
    acc = np.zeros((h, w)); amp = 1.0; tot = 0.0
    for o in range(octaves):
        acc += amp * value_noise(w, h, base_x << o, base_y << o, seed + 977 * o)
        tot += amp; amp *= gain
    return acc / tot


def voronoi(w: int, h: int, pts: np.ndarray):
    """Periodic Worley: pts (k,2) in pixel coords. Returns F1, F2, nearest index."""
    yy, xx = np.mgrid[0:h, 0:w].astype(float)
    best1 = np.full((h, w), 1e9); best2 = np.full((h, w), 1e9); idx = np.zeros((h, w), int)
    for i, (px, py) in enumerate(pts):
        dx = np.abs(xx - px); dx = np.minimum(dx, w - dx)
        dy = np.abs(yy - py); dy = np.minimum(dy, h - dy)
        d = np.sqrt(dx * dx + dy * dy)
        m1 = d < best1
        best2 = np.where(m1, best1, np.minimum(best2, d))
        idx = np.where(m1, i, idx)
        best1 = np.where(m1, d, best1)
    return best1, best2, idx


def jitter_grid(w, h, nx, ny, jit, r, stagger=False):
    pts = []
    for j in range(ny):
        for i in range(nx):
            ox = 0.5 if (stagger and j % 2) else 0.0
            pts.append(((i + ox + 0.5 + (r.random() - 0.5) * jit) * w / nx, (j + 0.5 + (r.random() - 0.5) * jit) * h / ny))
    return np.array(pts) % [w, h]


# ---------------------------------------------------------------- shading
def normals(height: np.ndarray, strength: float = 1.0, wrap: bool = True) -> np.ndarray:
    if wrap:
        dx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5
        dy = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5
    else:
        dy, dx = np.gradient(height)
    n = np.dstack([-dx * strength, -dy * strength, np.ones_like(height)])
    return n / np.linalg.norm(n, axis=2, keepdims=True)


def lambert(n: np.ndarray, ambient: float = 0.35) -> np.ndarray:
    d = np.clip((n * LIGHT).sum(2), 0, 1)
    return ambient + (1 - ambient) * d


def quantize(v: np.ndarray, pal: np.ndarray, dither: float = 0.6, offset=(0, 0)) -> np.ndarray:
    """v in [0,1] -> RGB via ramp, ordered dithering between neighbouring steps."""
    h, w = v.shape
    n = len(pal)
    b = np.tile(BAYER4, (h // 4 + 2, w // 4 + 2))[offset[1]:offset[1] + h, offset[0]:offset[0] + w]
    i = np.floor(np.clip(v, 0, 1) * (n - 1) + 0.5 + (b - 0.5) * dither).astype(int)
    return pal[np.clip(i, 0, n - 1)]


def rgba(rgb: np.ndarray, alpha=None) -> np.ndarray:
    h, w = rgb.shape[:2]
    a = np.full((h, w), 255, np.uint8) if alpha is None else np.where(alpha, 255, 0).astype(np.uint8)
    return np.dstack([rgb.astype(np.uint8), a])


def outline(img: np.ndarray, color, inner_dark: float = 0.0) -> np.ndarray:
    """1-px coloured outline around opaque pixels (4-neighbour). inner_dark>0 also darkens the rim (selout)."""
    a = img[..., 3] > 0
    p = np.pad(a, 1)
    ring = (p[:-2, 1:-1] | p[2:, 1:-1] | p[1:-1, :-2] | p[1:-1, 2:]) & ~a
    out = img.copy()
    out[ring] = [*color, 255]
    if inner_dark > 0:
        edge = a & ~(p[:-2, 1:-1] & p[2:, 1:-1] & p[1:-1, :-2] & p[1:-1, 2:])
        out[edge, :3] = (out[edge, :3] * (1 - inner_dark)).astype(np.uint8)
    return out
