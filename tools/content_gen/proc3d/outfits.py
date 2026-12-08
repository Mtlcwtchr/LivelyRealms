"""LR-251: dress the hand-made pawn bodies by culture belt (recipes/pawn_outfits.json) and save one .blend each.

The bodies, heads, hands and face anchors come from models/pawn_base.blend (fem) and pawn_male.blend (male);
everything worn is rebuilt here: the garment is cloth-simulated (pawn_kit.garment), capes hang from the
shoulders and are pushed out of body + garment by ray casts (recipe "capes"), hair/hats are shells over the
head (pawn_kit.head_shell) plus braids, locks and the bashlyk's bent point, jewellery is small meshes placed by
ray casts. Colours are natural dyes from the recipe file.

  python outfits.py recipes/pawn_outfits.json out_dir [id ...]     (bpy 5.x module, headless)
  blender -b --factory-startup -P outfits.py -- recipes/pawn_outfits.json out_dir [id ...]
  then: LR_FRAMES=1 python scene6.py out_dir/<id>.blend gbuf_dir ; python pawn_sheet.py ...
        export_layers.py for the glTF layers + content/art3d/pawn_layers.json
"""
import json
import math
import os
import random
import sys

import bpy  # noqa: I001  (bpy first: it provides bmesh/mathutils)
import bmesh
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import pawn_kit as K  # noqa: E402
import scene as S  # noqa: E402
import sculpt as SC  # noqa: E402

BASES = {"fem": "models/pawn_base.blend", "male": "models/pawn_male.blend"}
KEEP = {"root", "body", "head", "hand_l", "hand_r", "thumb_l", "thumb_r", "nose", "ear_l", "ear_r"}
HC = K.HEAD_C
DYES = {}


# ------------------------------------------------------------------ small helpers
def lin3(rgb):
    return [K.lin(c) for c in rgb]


def col(name_or_rgb):
    return DYES[name_or_rgb] if isinstance(name_or_rgb, str) else name_or_rgb


def flat_mat(name, rgb):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    e = nt.nodes.new("ShaderNodeEmission")
    o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(e.outputs[0], o.inputs[0])
    e.inputs["Color"].default_value = (*lin3(col(rgb)), 1)
    return m


def recolor(mat_name, rgb):
    m = bpy.data.materials.get(mat_name)
    if not m:
        return
    for n in m.node_tree.nodes:
        if n.type == "EMISSION":
            n.inputs["Color"].default_value = (*lin3(col(rgb)), 1)


def link_new(name, bm, mat, parent, smooth=True):
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    for p in me.polygons:
        p.use_smooth = smooth
    me.materials.append(mat)
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    if parent is not None:
        K.parent_keep(o, parent)
    return o


def world_bm(objs):
    """one bmesh of the evaluated objects in world space"""
    dg = bpy.context.evaluated_depsgraph_get()
    bm = bmesh.new()
    for o in objs:
        me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
        me.transform(o.matrix_world)
        bm.from_mesh(me)
        bpy.data.meshes.remove(me)
    return bm


def bvh_of(objs):
    bm = world_bm(objs)
    t = BVHTree.FromBMesh(bm)
    bm.free()
    return t


def collider_of(objs, name="collider"):
    bm = world_bm(objs)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me)
    bm.free()
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    o.modifiers.new("col", "COLLISION")
    o.collision.thickness_outer = 0.01
    o.collision.cloth_friction = 8.0
    return o


def surface(bvh, origin, direction, fallback):
    hit = bvh.ray_cast(origin, direction)
    return hit[0] if hit[0] else fallback


def anchor(name):
    o = bpy.data.objects.get("face_" + name)
    return o.matrix_world.translation.copy() if o else None


def noise_displace(o, scale, strength, kind="CLOUDS"):
    tex = bpy.data.textures.get(f"n_{kind}_{scale}") or bpy.data.textures.new(f"n_{kind}_{scale}", kind)
    tex.noise_scale = scale
    d = o.modifiers.new("noise", "DISPLACE")
    d.texture = tex
    d.strength = strength
    d.mid_level = 0.5
    return d


# ------------------------------------------------------------------ cloth material (node graph from the recipe)
class G:
    """tiny node-graph builder for an emission material driven by object coordinates"""

    def __init__(self, m):
        m.use_nodes = True
        self.nt = nt = m.node_tree
        for n in list(nt.nodes):
            nt.nodes.remove(n)
        self.e = nt.nodes.new("ShaderNodeEmission")
        o = nt.nodes.new("ShaderNodeOutputMaterial")
        nt.links.new(self.e.outputs[0], o.inputs[0])
        tc = nt.nodes.new("ShaderNodeTexCoord")
        sp = nt.nodes.new("ShaderNodeSeparateXYZ")
        nt.links.new(tc.outputs["Object"], sp.inputs[0])
        self.co = tc.outputs["Object"]
        self.x, self.y, self.z = sp.outputs[0], sp.outputs[1], sp.outputs[2]

    def _in(self, sock, v):
        if hasattr(v, "is_output"):
            self.nt.links.new(v, sock)
        else:
            sock.default_value = v

    def m(self, op, a, b=0.0):
        n = self.nt.nodes.new("ShaderNodeMath")
        n.operation = op
        self._in(n.inputs[0], a)
        self._in(n.inputs[1], b)
        return n.outputs[0]

    def rgb(self, c):
        n = self.nt.nodes.new("ShaderNodeRGB")
        n.outputs[0].default_value = (*lin3(col(c)), 1)
        return n.outputs[0]

    def mix(self, a, b, fac):
        n = self.nt.nodes.new("ShaderNodeMix")
        n.data_type = "RGBA"
        ins = {i.identifier: i for i in n.inputs}
        self._in(ins["Factor_Float"], fac)
        self._in(ins["A_Color"], a)
        self._in(ins["B_Color"], b)
        return next(o for o in n.outputs if o.identifier == "Result_Color")

    def between(self, v, lo, hi):
        return self.m("MULTIPLY", self.m("GREATER_THAN", v, lo), self.m("LESS_THAN", v, hi))

    def out(self, c):
        self.nt.links.new(c, self.e.inputs["Color"])


def cloth_material(name, spec, zmin, zmax):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    g = G(m)
    c = g.rgb(spec["base"])
    if spec.get("under"):   # apron dress: the undertunic shows above the dress line and between the straps
        up = g.m("GREATER_THAN", g.z, zmax - 0.15)
        c = g.mix(c, g.rgb(spec["under"]), up)
    p = spec.get("pattern")
    if p and p["kind"] == "check":
        n = g.nt.nodes.new("ShaderNodeTexChecker")
        n.inputs["Scale"].default_value = 1.0 / p["size"]
        g.nt.links.new(g.co, n.inputs["Vector"])
        fac = g.m("MULTIPLY", n.outputs["Fac"], 0.55)       # woven check: half-strength crossing stripes
        c = g.mix(c, g.rgb(p["color"]), fac)
    elif p and p["kind"] == "fringe_tiers":
        # tiers of fringe wrapped around the body (kaunakes): a dark scalloped edge every step
        wig = g.m("MULTIPLY", g.m("SINE", g.m("MULTIPLY", g.m("ARCTAN2", g.x, g.y), 22.0)), 0.006)
        t = g.m("FRACT", g.m("DIVIDE", g.m("ADD", g.z, wig), p["step"]))
        c = g.mix(c, g.rgb(p["color"]), g.m("LESS_THAN", t, 0.26))
        c = g.mix(c, g.rgb([v * 0.8 for v in col(p["color"])]), g.m("LESS_THAN", t, 0.08))
    e = spec.get("edge")
    if e:   # wrap-over front edge (kaftan): from the neck down-left to the waist, then straight to the hem
        f = g.nt.nodes.new("ShaderNodeMapRange")
        f.clamp = True
        g._in(f.inputs["Value"], g.z)
        f.inputs["From Min"].default_value = 0.95
        f.inputs["From Max"].default_value = 0.62
        f.inputs["To Min"].default_value = 0.0
        f.inputs["To Max"].default_value = 0.12
        d = g.m("ABSOLUTE", g.m("SUBTRACT", g.x, f.outputs[0]))
        on = g.m("MULTIPLY", g.m("LESS_THAN", d, 0.02), g.m("LESS_THAN", g.y, 0.0))
        c = g.mix(c, g.rgb(e["color"]), on)
    for b in spec.get("bands", []):
        if b["at"] == "hem":
            lo, hi = zmin + b["from"], zmin + b["to"]
        else:
            lo, hi = zmax - b["to"], zmax - b["from"]
        c = g.mix(c, g.rgb(b["color"]), g.between(g.z, lo, hi))
    g.out(c)
    return m


# ------------------------------------------------------------------ load
def load(base):
    S.reset()
    with bpy.data.libraries.load(os.path.join(HERE, BASES[base]), link=False) as (src, dst):
        dst.objects = list(src.objects)
    for o in dst.objects:
        bpy.context.scene.collection.objects.link(o)
    bpy.context.view_layer.update()   # matrix_world of appended children is stale until an update
    return {o.name for o in dst.objects}


def drop(names):
    for n in list(names):
        o = bpy.data.objects.get(n)
        if o:
            bpy.data.objects.remove(o)


# ------------------------------------------------------------------ garment, cape, trims
def dress(ob, g, cuts):
    body = bpy.data.objects["body"]
    flat_mat("garment", g["base"])
    flat_mat("belt", g.get("belt", "walnut"))
    kw = dict(cuts[g["cut"]])
    kw = {k: (tuple(v) if isinstance(v, list) else v) for k, v in kw.items() if not k.startswith("_")}
    if "belt" not in g:
        kw["belt_on"] = False
    ch = K.garment(body, "garment", frames=60, **kw)
    zs = [v.co.z for v in ch.data.vertices]
    cloth_material("garment", g, min(zs), max(zs))
    if g.get("fur_hem"):
        fur_hem(ch, col(g["fur_hem"]))
    if g.get("plaques"):
        plaques(col(g["plaques"]))
    return ch


def fur_hem(ch, rgb, NU=72, NV=36):
    V = ch.data.vertices
    ring = [V[NV * NU + i].co.copy() for i in range(0, NU, 2)]
    cc = sum(ring, Vector()) / len(ring)
    pts = [Vector((p.x + (p.x - cc.x) * 0.06, p.y + (p.y - cc.y) * 0.06, p.z + 0.02)) for p in ring]
    o = K.tube("fur_hem", pts, 0.024, flat_mat("fur_hem", rgb), nv=8)
    noise_displace(o, 0.02, 0.012)
    K.parent_keep(o, bpy.data.objects["body"])


def plaques(rgb):
    belt = bpy.data.objects.get("belt")
    if not belt:
        return
    pts = [belt.matrix_world @ v.co for v in belt.data.vertices]
    c = sum(pts, Vector()) / len(pts)
    m = flat_mat("plaque", rgb)
    for a in range(-60, 61, 24):
        t = math.radians(a)
        want = Vector((math.sin(t), -math.cos(t), 0))
        p = max(pts, key=lambda q: Vector((q.x - c.x, q.y - c.y, 0)).normalized().dot(want) * 10 + (q - c).length)
        d = Vector((p.x - c.x, p.y - c.y, 0)).normalized()
        o = K.ellip("plaque", (p.x + d.x * 0.004, p.y + d.y * 0.004, c.z), (0.016, 0.016, 0.016), m)
        o.scale = (1.0, 1.0, 1.0)
        K.parent_keep(o, bpy.data.objects["body"])


CAPE_DEF = {"a0": 120, "length": 0.5, "widen": 0.15, "folds": 7, "fold_amp": 0.02, "clear": 0.014,
            "rx": 0.205, "ry": 0.125, "yc": 0.01, "hem_wave": 0.012, "side_widen": 0.4}


def cape(spec, wear, shapes):
    """a cloak panel hung from an arc over the shoulders and across the back (cloak, brat, shawl).
    No cloth solver (it crumpled the thin panel on the body): every column falls straight down from its pin
    and is pushed out of body + garment by ray casts (never inside), the hem flares, soft vertical folds
    are added outward only. Shape keys per kind in the recipe ("capes")."""
    body = bpy.data.objects["body"]
    P = dict(CAPE_DEF)
    P.update(shapes.get(spec["kind"], {}))
    P.update(spec.get("shape", {}))
    bvh = bvh_of([body] + wear)
    NU, NV = 41, 34
    yc = P["yc"]
    cols = []
    for i in range(NU):
        u = i / (NU - 1) * 2 - 1
        a = math.radians(P["a0"] * u)
        x, y = P["rx"] * math.sin(a), P["ry"] * math.cos(a) + yc
        p = surface(bvh, Vector((x, y, 1.5)), Vector((0, 0, -1)), Vector((x, y, 0.9)))
        d = Vector((x, y - yc, 0))
        r0 = d.length
        d.normalize()
        ztop = max(p.z + 0.012, 0.86)
        rows = []
        r = r0
        for j in range(NV + 1):
            t = j / NV
            z = ztop - P["length"] * t
            h = bvh.ray_cast(Vector((d.x * 1.0, yc + d.y * 1.0, z)), -d)
            rs = (Vector((h[0].x, h[0].y - yc, 0)).length if h[0] else 0.0) + P["clear"]
            r = max(r, rs)
            rows.append([t, z, r, rs])
        cols.append((u, a, d, rows))
    for _ in range(4):       # smooth the radii across columns and rows, then push out of the body again
        R = [[row[2] for row in c[3]] for c in cols]
        for i in range(NU):
            for j in range(1, NV + 1):
                nb = [R[k][j] for k in (i - 1, i + 1) if 0 <= k < NU] + [R[i][j - 1]] + ([R[i][j + 1]] if j < NV else [])
                cols[i][3][j][2] = max(0.5 * R[i][j] + 0.5 * sum(nb) / len(nb), cols[i][3][j][3])
    bm = bmesh.new()
    grid = []
    for u, a, d, rows in cols:
        side = P["side_widen"] + (1 - P["side_widen"]) * math.cos(a) ** 2   # flare most at the back
        ph = P["folds"] * math.pi * u
        colv = []
        for t, z, r, rs in rows:
            fold = P["fold_amp"] * min(1.0, t * 2.5) * (0.5 + 0.5 * math.sin(ph))
            rr = r + P["widen"] * side * t * t + fold
            zz = z - P["hem_wave"] * t ** 4 * (0.5 + 0.5 * math.sin(ph + 1.3))
            colv.append(bm.verts.new(Vector((d.x * rr, yc + d.y * rr, zz))))
        grid.append(colv)
    for i in range(NU - 1):
        for j in range(NV):
            bm.faces.new((grid[i][j], grid[i + 1][j], grid[i + 1][j + 1], grid[i][j + 1]))
    zs = [v.co.z for v in bm.verts]
    ob = link_new("cape", bm, cloth_material("cape", spec, min(zs), max(zs)), body)
    so = ob.modifiers.new("thick", "SOLIDIFY")
    so.thickness = 0.01
    so.offset = 0.0
    sd = ob.modifiers.new("sub", "SUBSURF")
    sd.levels = sd.render_levels = 1
    if spec.get("fur_collar"):
        fur_collar(col(spec["fur_collar"]), wear + [ob])
    if spec.get("brooch"):
        ring_brooch(col(spec["brooch"]), wear + [ob], side=-1)
    return ob


def fur_collar(rgb, wear):
    """a thick fur roll lying round the neck on the cloak's top edge, closed in front under the chin"""
    body = bpy.data.objects["body"]
    bvh = bvh_of([body] + wear)
    pts = []
    for k in range(40):
        a = 2 * math.pi * k / 40
        x, y = 0.172 * math.sin(a), 0.122 * math.cos(a) + 0.008
        p = surface(bvh, Vector((x, y, 1.5)), Vector((0, 0, -1)), Vector((x, y, 0.92)))
        pts.append(Vector((x * 1.04, y * 1.04, min(p.z + 0.03, 0.91 if y < 0 else 1.0))))
    o = K.tube("fur_collar", pts, 0.05, flat_mat("fur_collar", rgb), nv=10)
    sd = o.modifiers.new("sub", "SUBSURF")
    sd.levels = sd.render_levels = 1
    noise_displace(o, 0.012, 0.026)
    K.parent_keep(o, body)


def ring_brooch(rgb, wear, side=-1):
    """penannular brooch (ring + pin) on the front of the shoulder (side -1 = right), facing the camera"""
    body = bpy.data.objects["body"]
    bvh = bvh_of([body] + wear)
    m = flat_mat("brooch", rgb)
    x, z = side * 0.135, 0.875
    h = surface(bvh, Vector((x, -1.0, z)), Vector((0, 1, 0)), Vector((x, -0.13, z)))
    c = Vector((x, h.y - 0.018, z))
    tilt = Matrix.Rotation(math.radians(-30), 3, "X")       # lean back toward the oblique camera
    R = 0.034
    ring = [c + tilt @ Vector((R * math.cos(t), 0, R * math.sin(t)))
            for t in (math.radians(-60 + 300 * k / 23) for k in range(24))]
    K.parent_keep(K.tube("brooch", ring, 0.0085, m, closed=False, nv=6), body)
    for t in (math.radians(-60), math.radians(240)):           # knobbed terminals of the open ring
        q = c + tilt @ Vector((R * math.cos(t), 0, R * math.sin(t)))
        K.parent_keep(K.ellip("brooch", tuple(q), (0.013, 0.011, 0.013), m), body)
    pin = [c + tilt @ Vector((0.012, -0.004, R + 0.016)), c + tilt @ Vector((-0.012, -0.004, -R - 0.03))]
    K.parent_keep(K.tube("brooch", pin, 0.0055, m, closed=False, nv=6), body)


def collar(spec, wear):
    """broad bead collar (usekh): an annulus lying on the shoulders, concentric bead rows"""
    body = bpy.data.objects["body"]
    bvh = bvh_of([body] + wear)
    rings = spec["rings"]
    r0, r1, NU, NV = 0.075, 0.2, 72, len(rings) * 5
    bm = bmesh.new()
    rows = []
    prev = [0.95] * NU
    for j in range(NV + 1):
        r = r0 + (r1 - r0) * j / NV
        row = []
        for i in range(NU):
            a = 2 * math.pi * i / NU
            x, y = r * math.sin(a) * 1.05, -r * math.cos(a) * 0.56 + 0.005
            p = surface(bvh, Vector((x, y, 1.12)), Vector((0, 0, -1)), Vector((x, y, 0.0)))
            z = p.z + 0.02 if p.z > 0.8 else prev[i] - 0.006   # off the shoulders (back, sides): keep sloping
            prev[i] = z
            row.append(bm.verts.new(Vector((x, y, z))))
        rows.append(row)
    for j in range(NV):
        for i in range(NU):
            bm.faces.new((rows[j][i], rows[j][(i + 1) % NU], rows[j + 1][(i + 1) % NU], rows[j + 1][i]))
    m = bpy.data.materials.new("collar")
    g = G(m)
    v = g.nt.nodes.new("ShaderNodeCombineXYZ")
    g._in(v.inputs[0], g.m("DIVIDE", g.x, 1.05))
    g._in(v.inputs[1], g.m("DIVIDE", g.m("SUBTRACT", g.y, 0.005), 0.56))
    ln = g.nt.nodes.new("ShaderNodeVectorMath")
    ln.operation = "LENGTH"
    g.nt.links.new(v.outputs[0], ln.inputs[0])
    r = ln.outputs["Value"]
    c = g.rgb(rings[0])
    for k, rc in enumerate(rings[1:], 1):
        c = g.mix(c, g.rgb(rc), g.m("GREATER_THAN", r, r0 + (r1 - r0) * k / len(rings)))
    g.out(c)
    o = link_new("collar", bm, m, body)
    so = o.modifiers.new("thick", "SOLIDIFY")
    so.thickness = 0.01
    so.offset = 1.0
    return o


def torc(spec, wear):
    """open neck ring on the collarbones, its terminals in front: lies low and forward of the chin so the
    oblique camera sees it over the beard line, pushed outside body + garment"""
    body = bpy.data.objects["body"]
    bvh = bvh_of([body] + wear)
    m = flat_mat("torc", col(spec["color"]))
    r, pts = 0.0125, []
    for k in range(25):
        a = math.radians(24 + 312 * k / 24)            # 0 = front (-y), the gap is in front
        d = Vector((math.sin(a), -math.cos(a), 0))
        z = 0.948 - 0.032 * math.cos(a)
        h = bvh.ray_cast(Vector((d.x, d.y - 0.005, z)), -d)
        rs = Vector((h[0].x, h[0].y + 0.005, 0)).length if h[0] else 0.0
        rr = max(math.hypot(0.118 * d.x, 0.102 * d.y), rs + r + 0.004)
        pts.append(Vector((d.x * rr, d.y * rr - 0.005, z)))
    K.parent_keep(K.tube("torc", pts, r, m, closed=False, nv=8), body)
    for p in (pts[0], pts[-1]):
        K.parent_keep(K.ellip("torc_end", tuple(p), (0.022, 0.02, 0.022), m), body)


def brooches(spec, wear):
    """apron dress: two oval brooches on the straps, a string of beads hanging between them"""
    body = bpy.data.objects["body"]
    bvh = bvh_of([body] + wear)
    bm_ = flat_mat("brooch", col(spec["color"]))
    ps = []
    for sx in (1, -1):
        p = surface(bvh, Vector((sx * 0.085, -1.0, 0.80)), Vector((0, 1, 0)), Vector((sx * 0.085, -0.12, 0.80)))
        ps.append(p)
        # tortoise brooch: a big domed oval shell with a raised boss on top
        K.parent_keep(K.ellip("brooch", (p.x, p.y - 0.014, p.z), (0.046, 0.022, 0.060), bm_), body)
        K.parent_keep(K.ellip("brooch", (p.x, p.y - 0.034, p.z + 0.004), (0.016, 0.010, 0.020), bm_), body)
    mats = [flat_mat(f"bead_{c}", col(c)) for c in spec["beads"]]
    a, b = ps
    n = 9
    for k in range(n):
        t = (k + 0.5) / n
        p = a.lerp(b, t)
        p = Vector((p.x, p.y - 0.012 - 0.02 * math.sin(math.pi * t), p.z - 0.07 - 0.10 * math.sin(math.pi * t)))
        q = surface(bvh, Vector((p.x, -1.0, p.z)), Vector((0, 1, 0)), p)
        y = min(p.y, q.y - 0.018)
        K.parent_keep(K.ellip("bead", (p.x, y, p.z), (0.017, 0.016, 0.017), mats[k % len(mats)], segs=(10, 8)), body)


# ------------------------------------------------------------------ hair, beards, hats
def hair_shell(name, tab, thick, mat, flare=0.0, part=False, jag=0.0, jag_n=18):
    """hair as a shell over the head: tab = hairline elevation (deg) by |azimuth| (0 front, 180 back);
    flare pushes the lower rim out (a wig's straight cut); part adds a centre parting groove;
    jag (deg) makes the fringe and the lower edge uneven: locks end at different lengths"""
    head = bpy.data.objects["head"]

    def mask(p):
        az, el = K._sph(p)
        a = math.radians(az)
        j = jag * (0.5 + 0.5 * math.cos(jag_n * a)) * (0.6 + 0.4 * math.sin(3 * a + 0.7))
        return K.smooth((el - K._tab(abs(az), tab) + j) / 5.0)

    def extra(v, m):
        az, el = K._sph(v.co)
        if flare:
            low = K.smooth((10 - el) / 50.0)
            v.co += Vector((v.co.x - HC.x, v.co.y - HC.y, 0)).normalized() * flare * low * m
        if part and el > 20 and abs(az) < 120:
            d = abs(az) * math.cos(math.radians(el))
            v.co += (v.co - HC).normalized() * (-0.008 * math.exp(-(d * d) / 8.0)) * m

    o = K.head_shell(head, name, mask, thick, extra, mat=mat)
    noise_displace(o, 0.03, 0.003)
    return o


def braid(name, pts, r0, r1, mat, parent):
    """a braid as a chain of overlapping beads (reads as plaits at pixel size), tapering, with a tie"""
    n = len(pts)
    for k, p in enumerate(pts):     # plait: the strands cross left/right, each bead tilted the other way
        t = k / max(1, n - 1)
        r = r0 + (r1 - r0) * t
        T = (pts[min(k + 1, n - 1)] - pts[max(k - 1, 0)]).normalized()
        side = T.cross(Vector((0, -1, 0)))
        side = side.normalized() if side.length > 1e-3 else Vector((1, 0, 0))
        sgn = 1 if k % 2 else -1
        q = p + side * (sgn * r * 0.35)
        o = K.ellip(name, (0, 0, 0), (r * 0.9, r * 0.8, r * 1.3), mat, segs=(10, 6))
        o.rotation_euler = T.to_track_quat("Z", "Y").to_euler()
        o.rotation_euler.rotate_axis("Y", math.radians(28 * sgn))
        o.location = q
        K.parent_keep(o, parent)


def path(a, b, c, n):
    return [K._qbez(a, b, c, k / (n - 1)) for k in range(n)]


def hang_locks(name, mat, parent, z_end=0.93, n=11, spread=0.15):
    """loose hair down the back to the shoulders: flat locks from the back of the head"""
    head = bpy.data.objects["head"]
    bvh, bmh = K._head_bvh(head)
    bmh.free()
    bm = bmesh.new()
    for k in range(n):
        u = (k / (n - 1) - 0.5) * 2
        az = math.radians(180 + u * 70)
        d = Vector((math.sin(az), -math.cos(az), 0.25)).normalized()
        s = surface(bvh, HC + d * 0.6, -d, HC + d * 0.2) + d * 0.02
        out = Vector((d.x, d.y, 0)).normalized()
        e = Vector((s.x * 1.25, s.y + 0.04, z_end + 0.03 * abs(u)))
        m = (s + e) / 2 + out * 0.05
        pts = []
        for j in range(14):
            t = j / 13
            p = K._qbez(s, m, e, t)
            pts.append((p, out, t))
        K._loft_lock(bm, pts, w0=0.045, w1=0.03, h=0.014)
    o = link_new(name, bm, mat, parent)
    sub = o.modifiers.new("sub", "SUBSURF")
    sub.levels = sub.render_levels = 1
    return o


CROP = [(0, 26), (35, 28), (58, 20), (82, -2), (96, -4), (106, 12), (122, 4), (145, -22), (180, -36)]
FEM_LINE = [(0, 24), (40, 22), (70, 8), (90, 0), (110, 6), (140, -24), (180, -34)]


def hair(h, base, names):
    head = bpy.data.objects["head"]
    style = h["style"]
    recolor("hair", h.get("color", "hair_dark"))
    hm = bpy.data.materials["hair"]
    orig = {"fem": ("hair", "locks", "bun"), "male": ("hair",)}[base]
    if style == "parted_bun" and base == "fem":
        return [bpy.data.objects[n] for n in orig if n in names]
    if style == "crop" and base == "male":
        SC.strands(bpy.data.objects["hair"], n=40, depth=0.0035)
        return [bpy.data.objects["hair"]]
    drop(orig + ("band",))
    out = []
    if style == "crop":
        out.append(K.crop_hair(head))
    elif style == "bob_wig":     # Nile wig: blunt fringe, straight cut at the jaw, flared rim, thin braids
        out.append(hair_shell("hair", [(0, 14), (36, 14), (52, -40), (180, -50)], 0.036, "hair", flare=0.03, jag=2.5, jag_n=28))
        SC.strands(out[-1], n=56, depth=0.006, ridged=True, rib=0.0008)
    elif style == "short_wig":
        out.append(hair_shell("hair", [(0, 20), (40, 18), (70, -14), (100, -24), (180, -32)], 0.03, "hair", jag=2.0, jag_n=24))
        SC.strands(out[-1], n=48, depth=0.005, ridged=True, rib=0.0012)
    elif style == "long":
        out.append(hair_shell("hair", FEM_LINE, 0.024, "hair", part=True, jag=6.0))
        SC.strands(out[-1], n=34, depth=0.0045, seed=1.0)
        out.append(hang_locks("locks", hm, head))
    elif style in ("braid_back", "braid_front"):
        out.append(hair_shell("hair", FEM_LINE, 0.022, "hair", part=True, jag=3.0))
        SC.strands(out[-1], n=40, depth=0.0035, seed=2.0)
        if style == "braid_back":
            a = HC + Vector((0, 0.17, -0.08))
            pts = path(a, a + Vector((0, 0.09, -0.12)), Vector((0, 0.17, 0.62)), 17)
            braid("braid", pts, 0.032, 0.022, hm, head)
        else:
            for sx in (1, -1):
                a = HC + Vector((sx * 0.15, 0.06, -0.10))
                pts = path(a, Vector((sx * 0.2, -0.02, 0.98)), Vector((sx * 0.13, -0.16, 0.66)), 16)
                braid("braid", pts, 0.028, 0.02, hm, head)
    return out


def beard(b):
    style = b.get("style", "short")
    bo = bpy.data.objects.get("beard")
    if style in ("none", "moustache") and bo:
        bpy.data.objects.remove(bo)
        bo = None
    head = bpy.data.objects["head"]
    hm = bpy.data.materials["hair"]
    mo = anchor("mouth")
    if bo:     # locks and curls on the beard shell; the long beards get volume below the chin
        SC.strands(bo, n=30, depth=0.004, curls=0.0025 if style in ("short", "long_ribbed") else 0.0,
                   bulk={"braided": 0.016, "long_ribbed": 0.008}.get(style, 0.004), seed=0.5)
    if style == "moustache" and mo:
        for sx in (1, -1):
            pts = [mo + Vector((sx * 0.006, -0.012, 0.022)), mo + Vector((sx * 0.04, -0.008, 0.008)),
                   mo + Vector((sx * 0.055, 0.0, -0.035))]
            K.parent_keep(K.tube("moustache", pts, 0.010, hm, closed=False, nv=6), head)
    if bo and style in ("long_ribbed", "braided"):
        vs = [bo.matrix_world @ v.co for v in bo.data.vertices]
        zmin = min(v.z for v in vs)
        low = [v for v in vs if v.z < zmin + 0.03]
        c = sum(low, Vector()) / len(low)
        if style == "long_ribbed":   # Twin Rivers: a long squared beard in ringlet rows
            for k in range(6):
                t = k / 5
                p = c + Vector((0, -0.01 + 0.025 * t, 0.01 - 0.042 * k))
                w = 0.085 - 0.02 * t
                for sx in (-2, -1, 0, 1, 2):    # a row of touching ringlets
                    K.parent_keep(K.ellip("beard_curl", (p.x + sx * w * 0.36, p.y - 0.004 * (2 - abs(sx)), p.z),
                                          (w * 0.24, 0.038, 0.028), hm, segs=(10, 6)), head)
        else:                         # North: a single braid under the chin
            c = c + Vector((0, -0.03, 0.02))     # from the front of the chin, hanging over the fur collar
            pts = path(c, c + Vector((0, -0.08, -0.06)), c + Vector((0, -0.1, -0.19)), 11)
            braid("beard_braid", pts, 0.03, 0.02, hm, head)


def headband(spec, worn):
    head = bpy.data.objects["head"]
    band = bpy.data.objects.get("band")
    if band and band.parent == head and not spec.get("new"):
        recolor("band", spec["color"])
        return
    m = flat_mat("headband", col(spec["color"]))
    bvh = bvh_of([head] + worn)
    pts = []
    for k in range(32):
        az = 2 * math.pi * k / 32
        el = math.radians(18 - 12 * (1 - math.cos(az)) / 2)
        d = Vector((math.sin(az) * math.cos(el), -math.cos(az) * math.cos(el), math.sin(el)))
        pts.append(surface(bvh, HC + d * 0.6, -d, HC + d * 0.24) + d * 0.004)
    K.parent_keep(K.tube("headband", pts, 0.011, m, nv=6), head)


def lathe_cone(name, base_c, r0, h, tilt, mat, parent, n=16, rows=10):
    bm = bmesh.new()
    R = Matrix.Rotation(math.radians(tilt), 3, "X")
    rings = []
    for j in range(rows + 1):
        t = j / rows
        r = r0 * (1 - t) ** 0.9 + 0.012 * t
        rings.append([bm.verts.new(base_c + R @ Vector((r * math.cos(2 * math.pi * i / n),
                                                          r * 0.9 * math.sin(2 * math.pi * i / n), h * t)))
                      for i in range(n)])
    for j in range(rows):
        for i in range(n):
            bm.faces.new((rings[j][i], rings[j][(i + 1) % n], rings[j + 1][(i + 1) % n], rings[j + 1][i]))
    bm.faces.new(list(reversed(rings[0])))
    return link_new(name, bm, mat, parent)


def bent_tip(name, base, mat, parent, n=16, nv=12):
    """the soft point of a bashlyk: a felt wedge, flat side to side, rising from the crown and folding
    back over the nape, rounded at the tip (not a stiff cone)"""
    A = base
    B = base + Vector((0, 0.03, 0.12))     # low rise, flops back and down like an empty felt sock
    C = base + Vector((0, 0.19, 0.0))
    bm = bmesh.new()
    rings = []
    X = Vector((1, 0, 0))
    for k in range(n):
        t = k / (n - 1)
        p = K._qbez(A, B, C, t)
        T = (K._qbez(A, B, C, min(1, t + 0.02)) - K._qbez(A, B, C, max(0, t - 0.02))).normalized()
        N = T.cross(X).normalized()
        f = (1 - t) ** 0.85
        wx = 0.03 + 0.055 * f            # side to side: a soft wedge, not a spike from the front
        wn = 0.032 + 0.08 * f            # front to back: broad at the crown, a blunt round end
        rings.append([bm.verts.new(p + X * wx * math.cos(2 * math.pi * i / nv) + N * wn * math.sin(2 * math.pi * i / nv))
                      for i in range(nv)])
    for k in range(n - 1):
        for i in range(nv):
            bm.faces.new((rings[k][i], rings[k][(i + 1) % nv], rings[k + 1][(i + 1) % nv], rings[k + 1][i]))
    bm.faces.new(list(reversed(rings[0])))
    tip = bm.verts.new(K._qbez(A, B, C, 1.0) + (C - B).normalized() * 0.025)
    for i in range(nv):
        bm.faces.new((rings[-1][i], rings[-1][(i + 1) % nv], tip))
    o = link_new(name, bm, mat, parent)
    sd = o.modifiers.new("sub", "SUBSURF")
    sd.levels = sd.render_levels = 2
    return o


def hat(spec):
    head = bpy.data.objects["head"]
    m = flat_mat("hat", col(spec["color"]))
    st = spec["style"]
    if st == "cap":
        hair_shell("hat", [(0, 16), (180, 8)], 0.05, "hat")
        if spec.get("trim"):
            pts = []
            for k in range(32):
                az = 2 * math.pi * k / 32
                el = math.radians(16 - 8 * (1 - math.cos(az)) / 2)
                d = Vector((math.sin(az) * math.cos(el), -math.cos(az) * math.cos(el), math.sin(el)))
                pts.append(HC + d * 0.25)
            t = K.tube("hat_trim", pts, 0.028, flat_mat("hat_trim", col(spec["trim"])), nv=8)
            noise_displace(t, 0.02, 0.012)
            K.parent_keep(t, head)
    elif st == "hood":    # bashlyk: felt hood over the ears and neck, a soft point bent back
        hair_shell("hat", [(0, 24), (40, 20), (55, -60), (180, -70)], 0.045, "hat", flare=0.01)
        bent_tip("hat_tip", HC + Vector((0, 0.05, 0.19)), m, head)
    elif st == "tall_cone":
        hair_shell("hat", [(0, 22), (180, 6)], 0.04, "hat")
        lathe_cone("hat_tip", HC + Vector((0, 0.03, 0.16)), 0.15, 0.42, -10, m, head)


# ------------------------------------------------------------------ main
def build(o, cuts, out_dir, shapes, heads=None):
    names = load(o["base"])
    faces = {n for n in names if n.startswith("face_")}
    keep = KEEP | faces | {"hair", "locks", "bun", "beard"} | ({"band"} if o.get("headband") else set())
    drop(names - keep)
    if heads and heads.get(o["base"]):
        SC.sculpt(heads[o["base"]])
    recolor("skin", DYES.get(o["skin"]) or o["skin"])
    worn_hair = hair(o["hair"], o["base"], names)
    if o["base"] == "male":
        beard(o.get("beard", {"style": "short"}))
    if o.get("hat"):
        hat(o["hat"])
    if o.get("headband"):
        if o["hair"]["style"] != "parted_bun":
            o["headband"]["new"] = True
        headband(o["headband"], worn_hair)
    ch = dress(names, o["garment"], cuts)
    wear = [ch]
    if o.get("collar"):
        wear.append(collar(o["collar"], wear))
    if o.get("brooches"):
        brooches(o["brooches"], wear)
    if o.get("torc"):
        torc(o["torc"], wear)
    if o.get("cape"):
        cape(o["cape"], wear, shapes)
    path_ = os.path.join(out_dir, o["id"] + ".blend")
    bpy.ops.wm.save_as_mainfile(filepath=path_)
    return path_


def main():
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]   # bpy module or blender -b -P
    rec, out = argv[0], argv[1]
    ids = argv[2:]
    R = json.load(open(rec))
    DYES.update({k: v for k, v in R["dyes"].items()})
    DYES.update({k: v for k, v in R["skins"].items()})
    os.makedirs(out, exist_ok=True)
    for o in R["outfits"]:
        if ids and o["id"] not in ids:
            continue
        random.seed(o["id"])
        print("LR251 built", build(o, R["cuts"], out, R.get("capes", {}), R.get("heads")), flush=True)


if __name__ == "__main__":
    main()
