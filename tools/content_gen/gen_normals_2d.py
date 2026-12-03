#!/usr/bin/env python3
"""LR-185: normal maps from the pictures themselves, for every atlas of the 2D client's 3D view:
build_mats (walls, coverings, floors, doors), furniture2d, nature_art, ground_detail.
Out: <atlas>_n.png next to each atlas, the same layout (so the atlas' json serves both).

A sprite's height is read from its own picture, as the normal-map tools for pixel art do:
  - an opaque, repeating picture (a wall, a covering, a floor, a ground tile): the brightness,
    a little smoothed, is the relief (stones stand out, joints sink); the slopes are taken
    round the picture's edges, so the map repeats as the picture does;
  - a cut-out thing (furniture, a rock, a bush, a tree's part): the brightness inside the
    outline plus a bevel from the outline inwards, so the thing is rounded and not flat.
The slopes (Sobel) give the normal; it is stored the usual way: R = x to the right, G = y up
(the picture's top), B = out of the picture, each (n * 0.5 + 0.5) * 255; A is the picture's own.
python3 tools/content_gen/gen_normals_2d.py"""
import json, os
import numpy as np
from PIL import Image
from scipy import ndimage

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SPR = os.path.join(ROOT, "content", "sprites_2d")
ATLASES = [("build_mats.json", 3.2), ("furniture2d.json", 2.6), ("nature_art.json", 2.6)]


def normals(rgba, strength):
    a = np.asarray(rgba, float)
    lum = (a[..., :3] @ np.array([0.299, 0.587, 0.114])) / 255.0
    alpha = a[..., 3] > 127
    solid = bool(alpha.all())
    if solid:
        mode = "wrap"
        h = ndimage.gaussian_filter(lum, 0.7, mode=mode)
    else:
        mode = "nearest"
        if not alpha.any():
            return np.zeros(a.shape, np.uint8)
        lum = np.where(alpha, lum, lum[alpha].mean())
        bevel = np.minimum(ndimage.distance_transform_edt(np.pad(alpha, 1))[1:-1, 1:-1], 5.0) / 5.0
        h = ndimage.gaussian_filter(lum, 0.7, mode=mode) * 0.6 + bevel * 0.9
    gx = ndimage.sobel(h, axis=1, mode=mode) / 8.0
    gy = ndimage.sobel(h, axis=0, mode=mode) / 8.0
    n = np.dstack([-gx * strength, gy * strength, np.ones_like(h)])
    n /= np.linalg.norm(n, axis=2, keepdims=True)
    out = np.zeros(a.shape, np.uint8)
    out[..., :3] = np.clip((n * 0.5 + 0.5) * 255 + 0.5, 0, 255).astype(np.uint8)
    out[..., 3] = a[..., 3].astype(np.uint8)
    out[~alpha] = 0
    return out


def atlas(json_name, strength):
    with open(os.path.join(SPR, json_name), encoding="utf-8") as f:
        d = json.load(f)
    image = d.get("image", json_name.replace(".json", ".png"))
    im = Image.open(os.path.join(SPR, image)).convert("RGBA")
    out = Image.new("RGBA", im.size, (0, 0, 0, 0))
    for name, r in d["sprites"].items():
        box = (r["x"], r["y"], r["x"] + r["w"], r["y"] + r["h"])
        out.paste(Image.fromarray(normals(im.crop(box), strength), "RGBA"), box[:2])
    path = os.path.join(SPR, image.replace(".png", "_n.png"))
    out.save(path, optimize=True)
    print(os.path.basename(path), out.size, len(d["sprites"]))


def ground():
    with open(os.path.join(SPR, "terrain_paint.json"), encoding="utf-8") as f:
        det = json.load(f).get("detail", {})
    image = det.get("image", "ground_detail.png")
    im = Image.open(os.path.join(SPR, image)).convert("RGBA")
    out = Image.new("RGBA", im.size, (0, 0, 0, 0))
    for name, r in det.get("tiles", {}).items():
        box = (r["x"], r["y"], r["x"] + r["w"], r["y"] + r["h"])
        out.paste(Image.fromarray(normals(im.crop(box), 3.0), "RGBA"), box[:2])
    out.save(os.path.join(SPR, image.replace(".png", "_n.png")), optimize=True)
    print(image.replace(".png", "_n.png"), out.size)


if __name__ == "__main__":
    for name, k in ATLASES:
        atlas(name, k)
    ground()
