"""LR-246: helpers used to model the 3D pawns in models/pawn_*.blend (run inside a live Blender).

The pawn body is lofted from cross-sections along the spine (superellipse rings: half-width, front and
back depth), then shaped by smooth front features (breasts, clavicles, navel, the V of the thighs).
Garments are a linen tube pinned on the shoulder ridge and belted, draped by the cloth solver and baked.

    exec(open(r".../pawn_kit.py").read())   # defines the functions below in the running Blender
"""
import math
import os

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

MODELS = os.path.join(os.path.dirname(os.path.abspath(bpy.data.filepath or __file__)))
CLOTH = ("chiton", "belt", "knot", "knot_end", "fibula")


def parent_keep(o, p):
    o.parent = p
    o.matrix_parent_inverse = p.matrix_world.inverted()


def lin(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def smooth(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3 - 2 * t)


# ------------------------------------------------------------------ body
def _ring(a, bf, bb, n, z, nu):
    pts = []
    for i in range(nu):
        t = 2 * math.pi * i / nu
        c, s = math.cos(t), math.sin(t)
        x = a * math.copysign(abs(c) ** (2 / n), c)
        d = bf if s < 0 else bb
        pts.append(Vector((x, d * math.copysign(abs(s) ** (2 / n), s), z)))
    return pts


def _densify(prof, steps=2):
    out = []
    for k in range(len(prof) - 1):
        a, b = prof[k], prof[k + 1]
        for s in range(steps):
            t = s / steps
            out.append(tuple(a[i] + (b[i] - a[i]) * t for i in range(5)))
    out.append(prof[-1])
    return out


def _seg_dist(p, a, b):
    ab = b - a
    t = max(0, min(1, (p - a).dot(ab) / ab.length_squared))
    return (p - (a + ab * t)).length


def make_body_mesh(name, prof, feats, nu=64):
    """prof: [(z, half-width, front depth, back depth, superellipse n)]; feats: smooth front features"""
    P = _densify(prof, 4)
    bm = bmesh.new()
    rows = [[bm.verts.new(p) for p in _ring(a, bf, bb, n, z, nu)] for z, a, bf, bb, n in P]
    for j in range(len(rows) - 1):
        for i in range(nu):
            bm.faces.new((rows[j][i], rows[j][(i + 1) % nu], rows[j + 1][(i + 1) % nu], rows[j + 1][i]))
    bm.faces.new(list(reversed(rows[0])))
    bm.faces.new(rows[-1])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    for v in bm.verts:
        x, y, z = v.co
        front = min(1.0, 1.4 * max(0.0, -y) / max(1e-4, abs(y) + abs(x) * 0.6))
        dy = 0.0
        for kind, *a in feats:
            if kind == "bump":      # (x0, z0, sx, sz, amp): gaussian, mirrored
                x0, z0, sx, sz, amp = a
                for xx in ((x0, -x0) if x0 else (0,)):
                    dy -= amp * math.exp(-((x - xx) ** 2 / (2 * sx * sx) + (z - z0) ** 2 / (2 * sz * sz))) * front
            elif kind == "dome":    # (x0, z0, rx, rz, amp, droop): a soft round dome, no peak, mirrored
                x0, z0, rx, rz, amp, droop = a
                for xx in (x0, -x0):
                    zz = z0 - droop * max(0.0, (z0 - z) / rz)   # fuller below the centre
                    q = ((x - xx) / rx) ** 2 + ((z - zz) / rz) ** 2
                    s = max(0.0, 1.0 - q)
                    dy -= amp * (s ** 0.5) * smooth(s / 0.7) * min(1.0, front * 1.3)
            elif kind == "groove":  # (a, b, width, depth): mirrored line dent
                A, B, w, dep = a
                for sg in (1, -1):
                    d = _seg_dist(Vector((x, 0, z)), Vector((A[0] * sg, 0, A[1])), Vector((B[0] * sg, 0, B[1])))
                    dy += dep * math.exp(-(d * d) / (2 * w * w)) * front
            elif kind == "ridge":   # (a, b, width, height): mirrored line raise (clavicle)
                A, B, w, h = a
                for sg in (1, -1):
                    d = _seg_dist(Vector((x, 0, z)), Vector((A[0] * sg, 0, A[1])), Vector((B[0] * sg, 0, B[1])))
                    dy -= h * math.exp(-(d * d) / (2 * w * w)) * front
            elif kind == "dent":    # (x0, z0, r, depth): centre-line dent (navel, jugular notch)
                x0, z0, r, dep = a
                dy += dep * math.exp(-((x - x0) ** 2 + (z - z0) ** 2) / (2 * r * r)) * front
        v.co.y += dy
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    return me


def set_body(body, prof, feats):
    me = make_body_mesh("body", prof, feats)
    me.transform(Matrix.Translation(-body.matrix_world.translation))
    old = body.data
    body.data = me
    if old.users == 0:
        bpy.data.meshes.remove(old)
    body.data.materials.append(bpy.data.materials["skin"])


FEM_PROF = [
    (0.305, 0.035, 0.030, 0.030, 2.0), (0.322, 0.110, 0.082, 0.082, 2.0), (0.355, 0.160, 0.110, 0.112, 2.2),
    (0.42, 0.178, 0.118, 0.128, 2.3), (0.50, 0.160, 0.112, 0.112, 2.3), (0.60, 0.136, 0.098, 0.094, 2.4),
    (0.69, 0.154, 0.106, 0.096, 2.5), (0.77, 0.180, 0.108, 0.098, 2.7), (0.835, 0.200, 0.100, 0.094, 2.9),
    (0.875, 0.206, 0.086, 0.088, 2.8), (0.900, 0.190, 0.070, 0.078, 2.4), (0.922, 0.150, 0.056, 0.070, 2.2),
    (0.945, 0.094, 0.050, 0.060, 2.0), (0.965, 0.058, 0.048, 0.052, 2.0), (0.99, 0.052, 0.050, 0.050, 2.0),
    (1.03, 0.050, 0.048, 0.048, 2.0)]
FEM_FEATS = [
    ("dome", 0.080, 0.748, 0.066, 0.064, 0.034, 0.012),          # small round breasts, smooth dome
    ("ridge", (0.02, 0.918), (0.135, 0.905), 0.008, 0.007),       # clavicles
    ("dent", 0.0, 0.925, 0.014, 0.012),                           # jugular notch
    ("dent", 0.0, 0.545, 0.009, 0.009),                           # navel
    ("groove", (0.14, 0.445), (0.012, 0.335), 0.011, 0.012),      # V of the thighs at the base
    ("groove", (0.0, 0.365), (0.0, 0.31), 0.008, 0.008)]
MALE_PROF = [
    (0.305, 0.035, 0.030, 0.030, 2.0), (0.322, 0.105, 0.080, 0.080, 2.0), (0.355, 0.145, 0.104, 0.106, 2.3),
    (0.42, 0.158, 0.112, 0.118, 2.4), (0.50, 0.156, 0.112, 0.110, 2.4), (0.60, 0.152, 0.106, 0.100, 2.5),
    (0.69, 0.176, 0.118, 0.104, 2.7), (0.77, 0.212, 0.124, 0.106, 3.0), (0.835, 0.240, 0.114, 0.104, 3.2),
    (0.875, 0.246, 0.094, 0.096, 3.0), (0.902, 0.226, 0.076, 0.084, 2.5), (0.925, 0.172, 0.064, 0.076, 2.2),
    (0.948, 0.112, 0.062, 0.068, 2.0), (0.968, 0.074, 0.062, 0.064, 2.0), (0.99, 0.068, 0.064, 0.062, 2.0),
    (1.03, 0.064, 0.060, 0.058, 2.0)]
MALE_FEATS = [
    ("bump", 0.075, 0.800, 0.058, 0.036, 0.014),                  # flat pectorals
    ("groove", (0.13, 0.762), (0.02, 0.768), 0.008, 0.006),
    ("groove", (0.0, 0.74), (0.0, 0.57), 0.006, 0.004),           # linea alba
    ("ridge", (0.02, 0.922), (0.15, 0.908), 0.008, 0.007),
    ("dent", 0.0, 0.928, 0.015, 0.012),
    ("dent", 0.0, 0.548, 0.009, 0.009),
    ("groove", (0.135, 0.46), (0.012, 0.335), 0.011, 0.012),
    ("groove", (0.0, 0.365), (0.0, 0.31), 0.008, 0.008)]


# ------------------------------------------------------------------ small meshes
def ellip(name, c, r, mat, segs=(12, 8)):
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=segs[0], v_segments=segs[1], radius=1.0)
    for v in bm.verts:
        v.co = Vector((v.co.x * r[0] + c[0], v.co.y * r[1] + c[1], v.co.z * r[2] + c[2]))
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    return o


def tube(name, pts, r, mat, closed=True, nv=6):
    bm = bmesh.new()
    rings = []
    n = len(pts)
    for k in range(n):
        p = Vector(pts[k])
        nxt = pts[(k + 1) % n] if closed else pts[min(k + 1, n - 1)]
        prv = pts[k - 1] if (closed or k) else pts[0]
        t = (Vector(nxt) - Vector(prv)).normalized()
        a = t.cross(Vector((0, 0, 1)))
        if a.length < 1e-4:
            a = Vector((1, 0, 0))
        a.normalize()
        b = t.cross(a)
        rings.append([bm.verts.new(p + (a * math.cos(2 * math.pi * j / nv) + b * math.sin(2 * math.pi * j / nv)) * r)
                      for j in range(nv)])
    for k in range(n if closed else n - 1):
        for j in range(nv):
            bm.faces.new((rings[k][j], rings[(k + 1) % n][j], rings[(k + 1) % n][(j + 1) % nv], rings[k][(j + 1) % nv]))
    if not closed:
        bm.faces.new(list(reversed(rings[0])))
        bm.faces.new(rings[-1])
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    return o


# ------------------------------------------------------------------ garment
def garment(body, mat_name, pin_sides=(1, -1), right_drop=0.0, RX=0.27, RY=0.165, HEM_Z=0.27,
            NU=72, NV=36, frames=60, flare_hem=0.22, belt_mat="belt", fib_mat="bronze", shrink_max=0.40,
            belt_on=True, fibulae=True):
    """sew a linen tube, pin its top edge on the shoulder ridge (pin_sides: +1 left, -1 right),
    belt it (cloth shrink), drape on the body and bake; right_drop lowers the free right edge (exomis)"""
    sc = bpy.context.scene
    for o in [o for o in bpy.data.objects if o.name.split(".")[0] in CLOTH + ("collider",)]:
        bpy.data.objects.remove(o)
    dg = bpy.context.evaluated_depsgraph_get()
    cme = bpy.data.meshes.new_from_object(body.evaluated_get(dg))
    cme.transform(body.matrix_world)
    col = bpy.data.objects.new("collider", cme)
    sc.collection.objects.link(col)
    bvh = BVHTree.FromObject(col, bpy.context.evaluated_depsgraph_get())

    def top_z(x, y):
        h = bvh.ray_cast(Vector((x, y, 1.5)), Vector((0, 0, -1)))
        return h[0].z if h[0] else 0.9

    SH_Z, WAIST_Z, K = 0.95, 0.60, 5
    bm = bmesh.new()
    rows = []
    for j in range(NV + 1):
        z = SH_Z - (SH_Z - HEM_Z) * j / NV
        flare = 1.0 + flare_hem * max(0.0, (WAIST_Z - z) / (WAIST_Z - HEM_Z))
        row = []
        for i in range(NU):
            a = 2 * math.pi * i / NU
            tx, ty = RX * flare * math.cos(a), RY * flare * math.sin(a)
            p = Vector((tx, ty, z))
            side = 1 if tx > 0 else -1
            if j < K:
                t = j / K
                ax = abs(tx)
                if 0.07 < ax < 0.215 and side in pin_sides:     # shoulder seam on the ridge
                    ridge = Vector((tx, 0.005, top_z(tx, 0.005) + 0.012))
                    p = ridge.lerp(Vector((tx, ty, ridge.z - 0.10)), t) if j else ridge
                elif ax <= 0.07:                                 # neckline, free
                    p = Vector((tx, ty * 0.75, 0.915 - 0.08 * t))
                else:                                            # armhole, free; high and closed enough that
                    p = Vector((tx, ty * (0.6 + 0.4 * t), 0.905 - 0.1 * t))   # no skin shows (armless pawn)
            if right_drop and tx < 0.07 and j < K + 4:
                k = min(1.0, (0.07 - tx) / 0.24)
                p = Vector((p.x, p.y if j >= K else ty * (0.75 + 0.25 * k),
                            min(p.z, SH_Z - right_drop * k - 0.02 - (SH_Z - HEM_Z) * j / NV * 0.6)))
            row.append(bm.verts.new(p))
        rows.append(row)
    for j in range(NV):
        for i in range(NU):
            bm.faces.new((rows[j][i], rows[j][(i + 1) % NU], rows[j + 1][(i + 1) % NU], rows[j + 1][i]))
    me = bpy.data.meshes.new("chiton")
    bm.to_mesh(me)
    bm.free()
    ch = bpy.data.objects.new("chiton", me)
    sc.collection.objects.link(ch)
    pin = ch.vertex_groups.new(name="pin")
    belt = ch.vertex_groups.new(name="belt")
    wj = min(range(NV + 1), key=lambda j: abs((SH_Z - (SH_Z - HEM_Z) * j / NV) - WAIST_Z))
    for i in range(NU):
        v = me.vertices[i]
        if 0.07 < abs(v.co.x) < 0.215 and (1 if v.co.x > 0 else -1) in pin_sides:
            pin.add([i], 1.0, "REPLACE")
    for j in (wj, wj + 1):
        belt.add([j * NU + i for i in range(NU)], 1.0, "REPLACE")
    col.modifiers.new("col", "COLLISION")
    col.collision.thickness_outer = 0.01
    col.collision.cloth_friction = 8.0
    cl = ch.modifiers.new("cloth", "CLOTH")
    s = cl.settings
    s.quality = 10
    s.mass = 0.15
    s.tension_stiffness = s.compression_stiffness = 12
    s.shear_stiffness = 4
    s.bending_stiffness = 0.6
    s.air_damping = 1.5
    s.vertex_group_mass = "pin"
    s.vertex_group_shrink = "belt"
    s.shrink_min = 0.0
    s.shrink_max = shrink_max
    cl.collision_settings.use_self_collision = True
    cl.collision_settings.self_distance_min = 0.004
    cl.collision_settings.distance_min = 0.006
    cl.point_cache.frame_start = 1
    cl.point_cache.frame_end = frames
    for f in range(1, frames + 1):
        sc.frame_set(f)
    dg = bpy.context.evaluated_depsgraph_get()
    baked = bpy.data.meshes.new_from_object(ch.evaluated_get(dg))
    ch.modifiers.clear()
    ch.data = baked
    sc.frame_set(1)
    bpy.data.objects.remove(col)
    for p in baked.polygons:
        p.use_smooth = True
    sm = ch.modifiers.new("smooth", "CORRECTIVE_SMOOTH")
    sm.iterations = 6
    sm.smooth_type = "LENGTH_WEIGHTED"
    so = ch.modifiers.new("thick", "SOLIDIFY")
    so.thickness = 0.008
    so.offset = 1.0
    sd = ch.modifiers.new("sub", "SUBSURF")
    sd.levels = sd.render_levels = 1
    ch.data.materials.append(bpy.data.materials[mat_name])
    V = ch.data.vertices
    ring = [V[wj * NU + i].co.copy() for i in range(0, NU, 2)]
    cc = sum(ring, Vector()) / len(ring)
    pts = []
    for v in ring:
        d = Vector((v.x - cc.x, v.y - cc.y, 0)).normalized()
        pts.append(Vector((v.x + d.x * 0.014, v.y + d.y * 0.014, v.z)))
    bmat, fmat = bpy.data.materials[belt_mat], bpy.data.materials[fib_mat]
    objs = []
    if belt_on:
        objs.append(tube("belt", pts, 0.013, bmat))
        fr = min(pts, key=lambda p: p.y)
        objs.append(ellip("knot", (fr.x + 0.05, fr.y - 0.006, fr.z - 0.005), (0.024, 0.016, 0.03), bmat))
        objs.append(tube("knot_end", [Vector((fr.x + 0.05, fr.y - 0.01, fr.z - 0.02)),
                                      Vector((fr.x + 0.06, fr.y - 0.014, fr.z - 0.08))], 0.008, bmat, closed=False))
    top = [V[i] for i in range(NU)]
    for sd_ in (pin_sides if fibulae else ()):
        for xx in (0.11, 0.185):
            v = min(top, key=lambda q: abs(q.co.x - sd_ * xx) + abs(q.co.y) * 0.5)
            objs.append(ellip("fibula", (v.co.x, v.co.y - 0.012, v.co.z + 0.008), (0.019, 0.010, 0.019), fmat))
    for o in objs + [ch]:
        parent_keep(o, body)
    return ch


def fit_bands(mat_name, ch):
    """move the hem border bands of a 'bands' material onto this garment's hem"""
    m = bpy.data.materials[mat_name]
    zmin = min(v.co.z for v in ch.data.vertices)
    vals = [zmin + 0.032, zmin + 0.042, zmin + 0.052, zmin + 0.062, 2.0]
    lo, hi = vals[0], vals[-1] + 1e-3
    mr = next(n for n in m.node_tree.nodes if n.type == "MAP_RANGE")
    mr.inputs["From Min"].default_value = lo
    mr.inputs["From Max"].default_value = hi
    cr = next(n for n in m.node_tree.nodes if n.type == "VALTORGB")
    prev = 0.0
    for el, v in zip(cr.color_ramp.elements, vals):
        el.position = prev
        prev = (v - lo) / (hi - lo)


# ------------------------------------------------------------------ shots
def shots(prefix, out_dir, nude=False):
    sc = bpy.context.scene
    cl = [o for o in bpy.data.objects if o.name.split(".")[0] in CLOTH]
    for o in cl:
        o.hide_render = o.hide_viewport = nude
    cam = bpy.data.objects["shot_cam"]
    sc.camera = cam
    tgt = Vector((0, 0, 0.88))
    views = {"front": (0, -1, 0), "side": (1, 0, 0), "back": (0, 1, 0),
             "top38": (0, -math.cos(math.radians(38)), math.sin(math.radians(38)))}
    for name, d in views.items():
        d = Vector(d).normalized()
        cam.location = tgt + d * 4.0
        cam.rotation_euler = (-d).to_track_quat("-Z", "Y").to_euler()
        sc.render.filepath = os.path.join(out_dir, f"{prefix}_{name}.png")
        bpy.ops.render.render(write_still=True)
    for o in cl:
        o.hide_render = o.hide_viewport = False


# ------------------------------------------------------------------ hair
HEAD_C = Vector((0, 0.02, 1.20))


def _head_bvh(head):
    dg = bpy.context.evaluated_depsgraph_get()
    hm = bpy.data.meshes.new_from_object(head.evaluated_get(dg))
    hm.transform(head.matrix_world)
    bm = bmesh.new()
    bm.from_mesh(hm)
    bpy.data.meshes.remove(hm)
    return BVHTree.FromBMesh(bm), bm


def _qbez(a, b, c, t):
    return a * (1 - t) ** 2 + b * 2 * t * (1 - t) + c * t * t


def _lock_path(surf, S, M, E, n=26, lift=0.010, bulge=0.018, wave=0.0, phase=0.0):
    pts = []
    for k in range(n):
        t = k / (n - 1)
        d = _qbez(S, M, E, t).normalized()
        pts.append((surf(d) + d * (lift + bulge * math.sin(math.pi * min(1.0, t * 1.15))), d, t))
    out = []
    for k, (p, d, t) in enumerate(pts):
        q = pts[min(k + 1, n - 1)][0] - pts[max(k - 1, 0)][0]
        B = q.normalized().cross(d).normalized()
        out.append((p + B * wave * math.sin(t * 3 * math.pi + phase) * math.sin(math.pi * t), d, t))
    return out


def _loft_lock(bm, path, w0, w1, h, nv=8):
    n = len(path)
    rings = []
    for k, (p, d, t) in enumerate(path):
        q = path[min(k + 1, n - 1)][0] - path[max(k - 1, 0)][0]
        T = q.normalized()
        B = T.cross(d).normalized()
        N = B.cross(T).normalized()
        root = min(1.0, t * 7)
        w = (w0 + (w1 - w0) * t) * (0.8 + 0.2 * root)
        hh = h * (0.3 + 0.7 * root)
        if k == n - 1:
            w *= 0.35
            hh *= 0.35
        rings.append([bm.verts.new(p - d * 0.006 * (1 - root) + B * w * math.cos(2 * math.pi * j / nv)
                                   + N * hh * math.sin(2 * math.pi * j / nv)) for j in range(nv)])
    for k in range(n - 1):
        for j in range(nv):
            bm.faces.new((rings[k][j], rings[k + 1][j], rings[k + 1][(j + 1) % nv], rings[k][(j + 1) % nv]))
    bm.faces.new(list(reversed(rings[0])))
    bm.faces.new(rings[-1])


def parted_locks(head, bun, seed=5):
    """long hair with a centre parting: locks start on the part line and sweep down over the temples,
    back to a knot at the nape (bun); back locks rise from the nape into the knot"""
    import random
    random.seed(seed)
    bvh, bmh = _head_bvh(head)
    bmh.free()

    def surf(d):
        hit = bvh.ray_cast(HEAD_C + d * 0.6, -d)
        return hit[0] if hit[0] else HEAD_C + d * 0.26

    endc = (bun - HEAD_C).normalized()
    bm = bmesh.new()
    NP = 9
    for side in (1, -1):
        for k in range(NP):
            t = k / (NP - 1)
            el = math.radians(26 + 58 * t)                       # along the part, forehead to crown
            S = Vector((side * 0.035, -math.cos(el), math.sin(el))).normalized()
            # front locks sweep sideways over the temple and behind the ear; crown locks go back
            M = Vector((side * (1.0 - 0.35 * t), -0.45 + 0.75 * t, 0.25 + 0.5 * t)).normalized()
            E = (endc + Vector((side * 0.3 * (1 - t), 0, 0.08))).normalized()
            wave = 0.012 * (1 - t)
            path = _lock_path(surf, S, M, E, lift=0.009, bulge=random.uniform(0.016, 0.026) * (1.2 - 0.4 * t),
                              wave=wave, phase=k * 0.8)
            _loft_lock(bm, path, w0=random.uniform(0.030, 0.036), w1=0.016, h=random.uniform(0.011, 0.014))
    for i in range(-4, 5):
        a = math.radians(180 + i * 17 + random.uniform(-3, 3))
        el = math.radians(-24 + 12 * (abs(i) / 4))
        S = Vector((math.sin(a) * math.cos(el), -math.cos(a) * math.cos(el), math.sin(el)))
        M = (S * 0.55 + endc * 0.45 + Vector((0, 0.05, 0.05))).normalized()
        E = (endc + Vector((math.sin(a) * 0.25, 0, -0.06))).normalized()
        _loft_lock(bm, _lock_path(surf, S, M, E, n=14, lift=0.014, bulge=0.010), w0=0.036, w1=0.022, h=0.011)
    me = bpy.data.meshes.new("locks")
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    o = bpy.data.objects.new("locks", me)
    bpy.context.scene.collection.objects.link(o)
    s = o.modifiers.new("sub", "SUBSURF")
    s.levels = s.render_levels = 1
    o.data.materials.append(bpy.data.materials["hair"])
    parent_keep(o, head)
    return o


def _sph(p):
    d = (p - HEAD_C).normalized()
    return math.degrees(math.atan2(d.x, -d.y)), math.degrees(math.asin(max(-1, min(1, d.z))))


def _tab(a, tab):
    for (a0, v0), (a1, v1) in zip(tab, tab[1:]):
        if a0 <= a <= a1:
            t = (a - a0) / (a1 - a0)
            t = t * t * (3 - 2 * t)
            return v0 + (v1 - v0) * t
    return tab[-1][1]


def head_shell(head, name, mask_fn, thick, extra=None, mat="hair"):
    """a shell over the head surface: mask 0..1 per point (smooth edges tuck under the skin)"""
    dg = bpy.context.evaluated_depsgraph_get()
    hm = bpy.data.meshes.new_from_object(head.evaluated_get(dg))
    hm.transform(head.matrix_world)
    bm = bmesh.new()
    bm.from_mesh(hm)
    bpy.data.meshes.remove(hm)
    bmesh.ops.subdivide_edges(bm, edges=bm.edges[:], cuts=2, use_grid_fill=True, smooth=1.0)
    bm.normal_update()
    ms = {v: mask_fn(v.co) for v in bm.verts}
    for v in bm.verts:
        m = ms[v]
        v.co += v.normal * (-0.003 + (thick + 0.003) * m)
        if extra and m > 0:
            extra(v, m)
    kill = [v for v in bm.verts if ms[v] <= 0 and all(ms[e.other_vert(v)] <= 0 for e in v.link_edges)]
    bmesh.ops.delete(bm, geom=kill, context="VERTS")
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = True
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    o.data.materials.append(bpy.data.materials[mat])
    parent_keep(o, head)
    return o


CROP_TAB = [(0, 25), (35, 28), (58, 20), (82, -2), (96, -4), (106, 12), (122, 4), (145, -22), (180, -36)]


def crop_hair(head, part_az=16.0, thick=0.018):
    """short crop with a side parting at azimuth part_az (+ = his left): the hairline notches up at the
    part, the part is a groove from the hairline to the crown, the hair swells away from it"""
    def line(az):
        base = _tab(abs(az), CROP_TAB)
        return base + 7.0 * math.exp(-((az - part_az) ** 2) / (2 * 5.0 ** 2))

    def mask(p):
        az, el = _sph(p)
        return smooth((el - line(az)) / 6.0)

    def part(v, m):
        az, el = _sph(v.co)
        if el > 75:
            return
        d = abs(az - part_az) * math.cos(math.radians(el))        # degrees of arc across the part
        along = smooth((75 - el) / 20)
        dep = -0.010 * math.exp(-(d * d) / (2 * 2.2 ** 2)) + 0.005 * math.exp(-((d - 9) ** 2) / (2 * 5 ** 2))
        v.co += (v.co - HEAD_C).normalized() * dep * along * m

    o = head_shell(head, "hair", mask, thick, part)
    tex = bpy.data.textures.get("crop") or bpy.data.textures.new("crop", "CLOUDS")
    tex.noise_scale = 0.03
    ds = o.modifiers.new("tufts", "DISPLACE")
    ds.texture = tex
    ds.strength = 0.004
    return o
