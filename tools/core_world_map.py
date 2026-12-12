# LR-364: a map of the core's world from its dumped fields (LR_CORE_WORLD_DUMP, tests/test_lr_core_world.cpp):
# biome colours under a hillshade, water, rivers. Standard library only.
#   python tools/core_world_map.py <dump dir> <out.png> [size_m] [scale]
import array
import math
import os
import struct
import sys
import zlib

BIOME = [(40, 70, 110), (60, 100, 140), (86, 104, 70), (128, 146, 86), (160, 150, 100), (62, 96, 52), (44, 74, 52),
         (130, 128, 110), (120, 118, 104), (112, 104, 96), (236, 238, 242), (196, 170, 120), (204, 190, 150)]


def png(path, w, h, rgb):
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as o:
        o.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def main():
    src, out = sys.argv[1], sys.argv[2]
    size_m = float(sys.argv[3]) if len(sys.argv) > 3 else 12000.0
    scale = int(sys.argv[4]) if len(sys.argv) > 4 else 2
    hgt = array.array("f")
    with open(os.path.join(src, "core_world_height.f32"), "rb") as f:
        hgt.frombytes(f.read())
    wat = array.array("f")
    with open(os.path.join(src, "core_world_water.f32"), "rb") as f:
        wat.frombytes(f.read())
    with open(os.path.join(src, "core_world_biome.u8"), "rb") as f:
        bio = f.read()
    n = int(math.isqrt(len(hgt)))
    cell = size_m / (n - 1)
    m = n // scale
    rgb = bytearray(m * m * 3)
    lx, ly, lz = -0.6, -0.6, 0.55
    ll = math.sqrt(lx * lx + ly * ly + lz * lz)
    for y in range(m):
        j = min(n - 2, y * scale)
        for x in range(m):
            i = min(n - 2, x * scale)
            k = j * n + i
            dzx = (hgt[k + 1] - hgt[k - 1 if i else k]) / (2 * cell)
            dzy = (hgt[k + n] - hgt[k - n if j else k]) / (2 * cell)
            nx, ny, nz = -dzx * 2.0, -dzy * 2.0, 1.0
            nl = math.sqrt(nx * nx + ny * ny + nz * nz)
            shade = max(0.0, (nx * lx + ny * ly + nz * lz) / (nl * ll))
            r, g, b = BIOME[bio[k]] if bio[k] < len(BIOME) else (255, 0, 255)
            if wat[k] > -1e8:
                d = max(0.0, wat[k] - hgt[k])
                f = 1.0 / (1.0 + d / 30.0)
                r, g, b = int(30 + 40 * f), int(60 + 50 * f), int(100 + 50 * f)
                shade = 0.85
            s = 0.35 + 0.85 * shade
            o = (y * m + x) * 3
            rgb[o], rgb[o + 1], rgb[o + 2] = min(255, int(r * s)), min(255, int(g * s)), min(255, int(b * s))
    rivers = os.path.join(src, "core_world_rivers.txt")
    if os.path.exists(rivers):
        for line in open(rivers):
            v = [float(t) for t in line.split()]
            for p in range(0, len(v) - 3, 3):
                x0, y0, x1, y1, wd = v[p], v[p + 1], v[p + 3], v[p + 4], v[p + 2]
                steps = max(1, int(math.hypot(x1 - x0, y1 - y0) / (cell * scale) * 2))
                for t in range(steps + 1):
                    px = int((x0 + (x1 - x0) * t / steps) / (cell * scale))
                    py = int((y0 + (y1 - y0) * t / steps) / (cell * scale))
                    if 0 <= px < m and 0 <= py < m and wd >= 2.0:
                        o = (py * m + px) * 3
                        a = min(1.0, wd / 12.0)
                        rgb[o] = int(rgb[o] * (1 - a) + 50 * a)
                        rgb[o + 1] = int(rgb[o + 1] * (1 - a) + 110 * a)
                        rgb[o + 2] = int(rgb[o + 2] * (1 - a) + 170 * a)
    png(out, m, m, rgb)
    print(f"{out}: {m}x{m}, height {min(hgt):.0f}..{max(hgt):.0f} m")


main()
