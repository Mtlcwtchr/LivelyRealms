"""LR-246 probe v7: RimWorld-like legless pawn wearing a cloth-simulated chiton.

The chiton is sewn as a real garment (a wide rectangle closed into a tube), pinned at the shoulders
by two fibulae on each side, cinched by a belt ring (cloth shrink), and draped by Blender's cloth solver
over the body (collision). The settled drape is baked to a mesh; sculpted details (belt cord, fibulae,
hem weight) are added on top; colour is our flat pixel material (bands in object space).

  python scene5.py out_dir      (bpy 5.3 from pip; headless)
"""
import math
import os
import sys

import bpy
import bmesh  # noqa: E402 (after bpy)
from mathutils import Euler, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scene as S  # noqa: E402
import scene3 as S3  # noqa: E402
from scene import attach, blob, cyl, ell, pivot, shell, tube  # noqa: E402

OUT = sys.argv[-1]
SKIN, HAIR, LIPS = S3.SKIN, S3.HAIR, S3.LIPS
LINEN, MADDER, BRONZE, LEATHER, ASH = S3.LINEN, S3.MADDER, S3.BRONZE, S3.LEATHER, S3.ASH

TORSO = [("ELLIPSOID", (0, 0, 0.8), 0.2, (1.15, 0.72, 0.95)),
         ("BALL", (0.17, 0, 0.88), 0.09, (1, 1, 1)), ("BALL", (-0.17, 0, 0.88), 0.09, (1, 1, 1)),
         ("ELLIPSOID", (0, 0, 0.6), 0.16, (1.0, 0.75, 1.0)),
         ("ELLIPSOID", (0, 0.01, 0.44), 0.19, (1.05, 0.8, 0.85))]

SHOULDER_Z = 0.975   # top edge of the garment
WAIST_Z = 0.6
HEM_Z = 0.27


def body_and_head(root):
    sk = S3.flat("skin", SKIN); hair = S3.flat("hair", HAIR)
    P = {}
    S3.shadow_disc(root, 0.26, 0.2)
    P["body"] = body = pivot("body", (0, 0, 0.3), root)
    P["torso"] = blob("torso", TORSO, sk, body, voxel=0.008, smooth=6)
    cyl("neck", (0, 0, 0.9), (0, 0, 1.0), 0.06, 0.055, sk, body)
    P["head"] = head = pivot("head", (0, 0, 0.98), body)
    head_el = [("ELLIPSOID", (0, 0.02, 1.18), 0.26, (1.0, 0.95, 1.0)),
               ("ELLIPSOID", (0, -0.05, 1.06), 0.19, (0.98, 0.85, 0.78)),
               ("BALL", (0, -0.15, 0.99), 0.07, (1, 1, 1)),
               ("ELLIPSOID", (0.26, 0.01, 1.12), 0.05, (0.5, 0.9, 1.2)), ("ELLIPSOID", (-0.26, 0.01, 1.12), 0.05, (0.5, 0.9, 1.2))]
    blob("head", head_el, sk, head, voxel=0.007, smooth=5)
    ell("nose", (0, -0.255, 1.1), (0.028, 0.03, 0.04), sk, head)
    for x in (0.09, -0.09):
        S3.eye("eye", x, -0.228, 1.15, 1.0, head)
        ell("brow", (x, -0.235, 1.215), (0.045, 0.012, 0.012), hair, head, rot=(0, -8 if x > 0 else 8, 0))
    ell("mouth", (0, -0.235, 1.035), (0.035, 0.01, 0.01), S3.flat("lips", LIPS), head)
    cap = [("ELLIPSOID", (0, 0.03, 1.19), 0.26, (1.0, 0.96, 1.0))]
    h1 = shell("hair_cap", cap, hair, head, 0.022, 1.0, 1.6, voxel=0.007, ymin=-0.13)
    S3.displace(h1, "WOOD", 0.02, 0.012, wood_type="BANDNOISE", noise_basis_2="SIN", turbulence=4)
    shell("hair_front", cap, hair, head, 0.022, 1.2, 1.6, voxel=0.007)
    for i in range(6):
        a = math.radians(-55 + i * 22)
        x0, y0 = math.sin(a) * 0.12, -math.cos(a) * 0.12
        tube(f"lock{i}", [(x0, y0, 1.44), (x0 * 1.9, y0 * 1.9 - 0.02, 1.37), (x0 * 2.2, y0 * 2.1 - 0.03, 1.25)], 0.032, hair, head, taper=[1.0, 1.1, 0.4])
    ell("bun", (0, 0.24, 1.3), (0.1, 0.09, 0.1), hair, head)
    for side, x in (("l", 0.3), ("r", -0.3)):
        h = pivot("hand_" + side, (x, -0.02, 0.55), body)
        blob("hand", [("ELLIPSOID", (x, -0.02, 0.55), 0.07, (0.85, 0.7, 1.1)),
                      ("BALL", (x - math.copysign(0.04, x), -0.06, 0.58), 0.035, (1, 1, 1))], sk, h, voxel=0.006, smooth=3)
        P["hand_" + side] = h
    return P


def sew_chiton(rx=0.3, ry=0.2, nu=72, nv=34):
    """a wide rectangle of linen closed into a tube (the Doric/Ionic chiton is one sewn rectangle):
    vertex groups: pin (shoulder seams + fibulae), belt (waist ring, shrunk by the solver)"""
    bm = bmesh.new()
    rows = []
    for j in range(nv + 1):
        z = SHOULDER_Z - (SHOULDER_Z - HEM_Z) * j / nv
        flare = 1.0 + 0.25 * max(0.0, (WAIST_Z - z) / (WAIST_Z - HEM_Z))  # skirt cut a little wider than the torso
        row = []
        for i in range(nu):
            a = 2 * math.pi * i / nu
            row.append(bm.verts.new((rx * flare * math.cos(a), ry * flare * math.sin(a), z)))
        rows.append(row)
    for j in range(nv):
        for i in range(nu):
            bm.faces.new((rows[j][i], rows[j][(i + 1) % nu], rows[j + 1][(i + 1) % nu], rows[j + 1][i]))
    me = bpy.data.meshes.new("chiton"); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new("chiton", me)
    bpy.context.scene.collection.objects.link(o)
    pin = o.vertex_groups.new(name="pin"); belt = o.vertex_groups.new(name="belt")
    wj = min(range(nv + 1), key=lambda j: abs((SHOULDER_Z - (SHOULDER_Z - HEM_Z) * j / nv) - WAIST_Z))
    for j in range(nv + 1):
        for i in range(nu):
            v = j * nu + i
            x, y, z = me.vertices[v].co
            # top edge: pinned only over the shoulders (the neckline front/back sags into folds)
            if j == 0 and abs(x) > 0.1:
                pin.add([v], 1.0, "REPLACE")
            if j in (wj, wj + 1):
                belt.add([v], 1.0, "REPLACE")
    return o, wj, nu


def drape(o, collider, frames=50):
    col = collider.modifiers.new("col", "COLLISION")
    collider.collision.thickness_outer = 0.012
    collider.collision.cloth_friction = 8.0
    cl = o.modifiers.new("cloth", "CLOTH")
    s = cl.settings
    s.quality = 10
    s.mass = 0.15                    # light linen
    s.tension_stiffness = s.compression_stiffness = 12
    s.shear_stiffness = 4
    s.bending_stiffness = 0.08       # soft: many small folds
    s.air_damping = 1.5
    s.vertex_group_mass = "pin"
    s.vertex_group_shrink = "belt"
    s.shrink_min = 0.0; s.shrink_max = 0.42  # weight 1 (belt ring) shrinks, the rest keeps its size
    cl.collision_settings.use_self_collision = True
    cl.collision_settings.self_distance_min = 0.004
    cl.collision_settings.distance_min = 0.006
    cl.point_cache.frame_start = 1; cl.point_cache.frame_end = frames
    sc = bpy.context.scene
    for f in range(1, frames + 1):
        sc.frame_set(f)
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
    o.modifiers.clear(); o.data = me
    collider.modifiers.remove(col)
    sc.frame_set(1)
    return o


def pawn7(root):
    P = body_and_head(root)
    body = P["body"]
    # the collider: the torso as it stands (world coords; the body pivot is still at its rest place)
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    tor = P["torso"]
    col_me = bpy.data.meshes.new_from_object(tor.evaluated_get(dg)); col_me.transform(tor.matrix_world)
    col = bpy.data.objects.new("collider", col_me); bpy.context.scene.collection.objects.link(col)
    ch, wj, nu = sew_chiton()
    drape(ch, col)
    bpy.data.objects.remove(col)
    # thickness + flat pixel material: madder hem band and a thin border, linen body
    ch.modifiers.new("thick", "SOLIDIFY").thickness = 0.008
    zs = [v.co.z for v in ch.data.vertices]
    zmin = min(zs)
    m = S3.bands("chiton7", [(zmin + 0.035, MADDER), (zmin + 0.045, LINEN), (zmin + 0.055, MADDER), (zmin + 0.065, LINEN), (2.0, LINEN)])
    ch.data.materials.append(m)
    for p in ch.data.polygons:
        p.use_smooth = True
    # belt cord: a tube through the settled waist ring, slightly outside the cloth
    ring = [ch.data.vertices[wj * nu + i].co.copy() for i in range(0, nu, 3)]
    c = Vector((sum(v.x for v in ring) / len(ring), sum(v.y for v in ring) / len(ring), 0))
    pts = []
    for v in ring + ring[:1]:
        d = Vector((v.x - c.x, v.y - c.y, 0)); d.normalize()
        pts.append((v.x + d.x * 0.012, v.y + d.y * 0.012, v.z))
    belt = S3.flat("belt", LEATHER)
    tube("belt", pts, 0.014, belt, None)
    ell("knot", (0.05, min(p[1] for p in pts) - 0.008, sum(p[2] for p in pts) / len(pts) - 0.01), (0.025, 0.018, 0.035), belt, None)
    # fibulae: bronze pins where the shoulder seam is held
    top = [ch.data.vertices[i].co for i in range(nu)]
    for side in (1, -1):
        for xx in (0.12, 0.2):
            v = min(top, key=lambda q: abs(q.x - side * xx) + (0 if q.y < 0 else 1))
            ell("fibula", (v.x, v.y - 0.01, v.z - 0.005), (0.02, 0.012, 0.02), S3.flat("bronze", BRONZE), None)
    # everything sewn in world space: hang it on the body so it follows the bob
    for o in list(bpy.context.scene.objects):
        if o.parent is None and o.name.split(".")[0] in ("chiton", "belt", "knot", "fibula"):
            attach(o, body)
    hr = P["hand_r"]; X = -0.3
    cyl("shaft", (X, -0.03, 0.0), (X, -0.03, 1.8), 0.016, 0.014, S3.flat("ash", ASH), hr)
    cyl("socket", (X, -0.03, 1.78), (X, -0.03, 1.86), 0.022, 0.016, S3.flat("bronze", BRONZE), hr)
    ell("blade", (X, -0.03, 1.98), (0.045, 0.01, 0.13), S3.flat("bronze", BRONZE), hr)
    return P


def main():
    os.makedirs(OUT, exist_ok=True)
    S3.shoot("pawn7", pawn7, S3.walk_pawn3, 4, 2.0, 0.9, OUT)


if __name__ == "__main__":
    main()
