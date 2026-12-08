"""LR-246: pixel sheet from a hand-polished .blend (models/pawn_base.blend, made in Blender with blender-mcp).

Expected hierarchy: root > body > head, hand_l, hand_r; face_* empties under head (pixel faces, faces.py).
The walk is procedural: deltas over the rest pose (body bob/sway, head tipped toward the camera, hands swing).

  python scene6.py models/pawn_base.blend out_dir
"""
import json
import math
import os
import sys

import bpy
from mathutils import Euler, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scene as S  # noqa: E402
import scene3 as S3  # noqa: E402
import scene5 as S5  # noqa: E402

SRC, OUT = sys.argv[-2], sys.argv[-1]
HEAD_TILT = 10  # face a little toward the camera, not looking at the sky


def load():
    # append the objects into our own fresh scene (opening the file would pull its EEVEE/GPU settings)
    S.reset(); S.MATS.clear()
    with bpy.data.libraries.load(SRC, link=False) as (src, dst):
        dst.objects = [n for n in src.objects]
    hide = set(filter(None, os.environ.get("LR_HIDE", "").split(",")))  # e.g. chiton,belt,knot,fibula: the bare body
    for o in dst.objects:
        if o is not None and o.type != "CAMERA" and o.name.split(".")[0] not in hide:
            bpy.context.scene.collection.objects.link(o)
    ob = bpy.data.objects
    P = {k: ob[k] for k in ("root", "body", "head", "hand_l", "hand_r")}
    P["face"] = {o.name[len("face_"):]: o for o in ob if o.type == "EMPTY" and o.name.startswith("face_")}
    P["rest"] = {k: (P[k].location.copy(), P[k].rotation_euler.copy()) for k in ("body", "head", "hand_l", "hand_r")}
    for o in list(ob):
        if o.type == "CAMERA":
            bpy.data.objects.remove(o)
    S3.shadow_disc(P["root"], 0.26, 0.2)
    return P


def skin_rgb():
    """sRGB of the skin material (outfits.py recolours it per people): faces.py lights the face with it"""
    m = bpy.data.materials.get("skin")
    e = next((n for n in m.node_tree.nodes if n.type == "EMISSION"), None) if m else None
    if not e:
        return [226, 168, 128]
    c = e.inputs["Color"].default_value
    return [round(255 * (12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055)) for v in c[:3]]


def walk(P, t):
    """a calm walk: two steps per cycle -> the body bobs twice, a slight lean-free sway, head steady
    (counter-rotates the sway), hands swing opposite each other; no drunken roll"""
    w = t * 2 * math.pi
    R = P["rest"]
    def put(k, dloc, drot):
        l, r = R[k]
        P[k].location = l + Vector(dloc)
        P[k].rotation_euler = Euler((r.x + drot[0], r.y + drot[1], r.z + drot[2]))
    sway = math.radians(1.2) * math.sin(w)
    put("body", (0, 0, 0.012 * (1 - math.cos(2 * w)) / 2), (0, sway, math.radians(1.5) * math.sin(w)))
    put("head", (0, 0, 0), (-math.radians(HEAD_TILT), -sway, -math.radians(1.0) * math.sin(w)))
    put("hand_l", (0, -0.07 * math.sin(w), 0.01 * (1 - math.cos(2 * w))), (0, 0, 0))
    put("hand_r", (0, 0.07 * math.sin(w), 0.01 * (1 - math.cos(2 * w))), (0, 0, 0))


def main(frames=int(os.environ.get("LR_FRAMES", "8")), size_m=2.0, target_z=0.9):
    os.makedirs(OUT, exist_ok=True)
    S3.PPM = int(os.environ.get("LR_PPM", "96"))
    P = load()
    S3.bake_modifiers()
    cam = S.camera(int(size_m * S3.PPM), size_m, target_z)
    name = os.environ.get("LR_NAME") or os.path.splitext(os.path.basename(SRC))[0]
    root = P["root"]
    for d, yaw in S.DIRS.items():
        root.rotation_euler = Euler((0, 0, math.radians(yaw)))
        for f in range(frames):
            walk(P, f / frames)
            base = os.path.join(OUT, f"{name}_{d}_{f}")
            S3.render_passes(base)
            fd = S5.face_data(P, cam)
            fd["skin"] = skin_rgb()
            with open(base + "_face.json", "w") as fh:
                json.dump(fd, fh)


if __name__ == "__main__":
    main()
