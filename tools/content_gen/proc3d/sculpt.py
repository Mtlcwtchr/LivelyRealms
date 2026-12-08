"""LR-251: soft sculpt of the pawn heads and strand texture of hair/beards, as code (reproducible, headless).

The head is a sphere-ish cage; sculpt() densifies it and moves every point radially from the head centre by
a field of soft bumps (brow ridge, nose bridge, cheekbones, cheeks, chin, jaw, temples, occiput, nape), the
amplitudes per sex come from the recipe ("heads"). The same field moves everything already sitting on the
head (hair, beard, nose, ears, face anchors), so nothing pokes through; the face anchors are then snapped
onto the new surface. strands() grooves a hair/beard shell into locks along the meridians from the crown.
Everything is sized for 96 px/m: 1 cm = 1 px, so bumps are 1-2.5 cm and grooves ~4 cm apart.
"""
import math

import bpy  # noqa: I001
from mathutils import Vector
from mathutils.bvhtree import BVHTree

import pawn_kit as K

HC = K.HEAD_C


def gauss(a, a0, s):
    return math.exp(-0.5 * ((a - a0) / s) ** 2)


def sph(p):
    d = p - HC
    n = d.length or 1.0
    return math.degrees(math.atan2(d.x, -d.y)), math.degrees(math.asin(max(-1.0, min(1.0, d.z / n))))


def field(p, H):
    """radial offset (m) at point p: az 0 = face, +-180 = back; el 0 = eye line, -90 = under the chin"""
    az, el = sph(p)
    a = abs(az)
    f = 0.0
    f += H.get("brow", 0) * gauss(el, 13, 5) * gauss(a, 0, 30)
    f -= H.get("socket", 0) * gauss(el, -4, 6) * gauss(a, 19, 8)
    f += H.get("bridge", 0) * gauss(a, 0, 5) * gauss(el, 2, 8)
    f += H.get("cheekbone", 0) * gauss(el, -13, 7) * gauss(a, 40, 11)
    f += H.get("cheek", 0) * gauss(el, -27, 10) * gauss(a, 30, 14)
    f += H.get("chin", 0) * gauss(el, -50, 9) * gauss(a, 0, 15)
    f += H.get("jaw", 0) * gauss(el, -44, 10) * gauss(a, 62, 17)
    f -= H.get("temple", 0) * gauss(el, 14, 10) * gauss(a, 80, 12)
    f += H.get("occiput", 0) * gauss(el, 8, 18) * gauss(a, 180, 38)
    f -= H.get("nape", 0) * gauss(el, -48, 12) * gauss(a, 180, 50)
    return f


def _move(p, H):
    d = p - HC
    if d.length < 1e-6:
        return p
    return p + d.normalized() * field(p, H)


def sculpt(H):
    """sculpt the head and carry everything on it; returns the head object"""
    head = bpy.data.objects["head"]
    dg = bpy.context.evaluated_depsgraph_get()
    sub = next((m for m in head.modifiers if m.type == "SUBSURF"), None)
    if sub:
        sub.levels = sub.render_levels = 3          # dense enough for 5-degree bumps
        dg = bpy.context.evaluated_depsgraph_get()
        me = bpy.data.meshes.new_from_object(head.evaluated_get(dg))
        head.modifiers.clear()
        head.data = me
    mw, mi = head.matrix_world.copy(), head.matrix_world.inverted()
    for v in head.data.vertices:
        v.co = mi @ _move(mw @ v.co, H)
    for p in head.data.polygons:
        p.use_smooth = True
    on_head = [o for o in bpy.data.objects if o.parent == head and o.type == "MESH"]
    for o in on_head:
        mw, mi = o.matrix_world.copy(), o.matrix_world.inverted()
        for v in o.data.vertices:
            v.co = mi @ _move(mw @ v.co, H)
    ears(head)
    snap_anchors(head)
    return head


def ears(head, depth=0.014):
    """cup the outer face of each ear (concha) and leave a rolled rim (helix)"""
    for name, sx in (("ear_l", 1), ("ear_r", -1)):
        o = bpy.data.objects.get(name)
        if not o:
            continue
        mw, mi = o.matrix_world.copy(), o.matrix_world.inverted()
        ps = [mw @ v.co for v in o.data.vertices]
        c = sum(ps, Vector()) / len(ps)
        R = max(Vector((0, p.y - c.y, p.z - c.z)).length for p in ps) or 1.0
        for v, p in zip(o.data.vertices, ps):
            out = (p.x - c.x) * sx
            r = Vector((0, p.y - c.y, p.z - c.z)).length / R
            if out > 0 and r < 0.8:
                bowl = depth * (1 - (r / 0.8) ** 2)
                p = p - Vector((sx * bowl, 0, 0))
            elif out > 0:
                p = p + Vector((sx * 0.004 * (1 - abs(r - 0.9) / 0.1), 0, 0))   # the rim stands out
            v.co = mi @ p


def snap_anchors(head):
    """put each face_* anchor back on the head surface, 4 mm out, along its ray from the head centre"""
    dg = bpy.context.evaluated_depsgraph_get()
    t = BVHTree.FromObject(head, dg)
    mi = head.matrix_world.inverted()
    for e in [o for o in bpy.data.objects if o.type == "EMPTY" and o.name.startswith("face_") and o.name != "face_head"]:
        p = e.matrix_world.translation.copy()
        d = (p - HC).normalized()
        lo = mi @ (HC + d * 0.6)
        ld = (mi.to_3x3() @ -d).normalized()
        hit = t.ray_cast(lo, ld)
        if hit[0] is None:
            continue
        e.matrix_world.translation = head.matrix_world @ hit[0] + d * 0.004
    bpy.context.view_layer.update()


def strands(o, n=36, depth=0.004, ridged=False, rib=0.0, bulk=0.0, curls=0.0, seed=0.0):
    """groove a hair/beard shell into locks: grooves along meridians from the crown (hair combed down),
    clumped (uneven width/depth), fading at the crown; ridged = narrow wig braids; rib = bumps along each
    braid; bulk pushes the low part out (beards); curls = round bumps (curly beards)"""
    mw, mi = o.matrix_world.copy(), o.matrix_world.inverted()
    me = o.data
    nrm = [mw.to_3x3() @ v.normal for v in me.vertices]
    for v, nv in zip(me.vertices, nrm):
        p = mw @ v.co
        az, el = sph(p)
        a = math.radians(az)
        crown = K.smooth((82 - el) / 20.0)
        clump = 0.65 + 0.35 * math.sin(3 * a + seed) * math.sin(5 * a + 1.3 + seed)
        if ridged:
            g = 2 * abs(math.cos(0.5 * n * a)) ** 0.5 - 1
        else:
            g = 0.6 * math.cos(n * a + 0.4 * math.sin(2 * a)) + 0.4 * math.cos(2.37 * n * a + 1.1 + seed)
        off = depth * g * clump * crown
        if rib:
            off += rib * math.sin(math.radians(el) * 45) * crown
        if curls:
            off += curls * math.sin(0.5 * n * a) * math.sin(math.radians(el) * 30)
        if bulk:
            off += bulk * K.smooth((-25 - el) / 25.0)
        v.co = mi @ (p + nv.normalized() * off)
