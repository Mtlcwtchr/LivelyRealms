"""LR-256: world decor and nature as 3D models built from code in Blender (bpy), rendered as a G-buffer
(albedo, camera normal, 16-bit depth, AO, sun light with cast shadows, glow mask) for pixel_decor.py.

  python decor.py out_dir [catalog|glade|turn]      (bpy 5.3 from pip; headless Cycles CPU)

Everything is procedural: shapes from primitives, metaballs and displacement, colours from constant
colour ramps over noise in object space (so a pattern sticks to the model), moss on up-facing faces,
growth rings on cut wood, weave on baskets. No textures, no generated images.
"""
import math
import os
import random
import sys

import bpy
from mathutils import Euler, Matrix, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scene as S  # noqa: E402

PITCH = S.PITCH
SHADOW = (255, 0, 255)


def lin(rgb):
    return [((c / 255 + 0.055) / 1.055) ** 2.4 if c > 10 else c / 255 / 12.92 for c in rgb]


# ------------------------------------------------------------------ materials (emission = albedo)
def _new(name):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    e = nt.nodes.new("ShaderNodeEmission"); o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(e.outputs[0], o.inputs[0])
    S.MATS[name] = m
    return m, nt, e


def _ramp(nt, stops):
    cr = nt.nodes.new("ShaderNodeValToRGB")
    cr.color_ramp.interpolation = "CONSTANT"
    els = cr.color_ramp.elements
    while len(els) < len(stops):
        els.new(0.5)
    for el, (pos, rgb) in zip(els, stops):
        el.position = pos; el.color = (*lin(rgb), 1)
    return cr


def _math(nt, op, a, b=None):
    n = nt.nodes.new("ShaderNodeMath"); n.operation = op
    for i, v in enumerate((a, b)):
        if v is None:
            continue
        if isinstance(v, (int, float)):
            n.inputs[i].default_value = v
        else:
            nt.links.new(v, n.inputs[i])
    return n.outputs[0]


def _noise(nt, vec, scale, detail=0.6, w=0.0, stretch=None):
    if stretch:
        mp = nt.nodes.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = stretch
        nt.links.new(vec, mp.inputs["Vector"]); vec = mp.outputs[0]
    nz = nt.nodes.new("ShaderNodeTexNoise"); nz.noise_dimensions = "4D"
    nz.inputs["Scale"].default_value = scale; nz.inputs["Detail"].default_value = detail; nz.inputs["W"].default_value = w
    nt.links.new(vec, nz.inputs["Vector"])
    return nz.outputs["Fac"]


def pm(name, tones, scale=4.0, alt=None, alt_tones=None, thr=0.55, stretch=None, seed=0.0, alt_kind="noise", freq=40.0, cells=0.0):
    """tones: 2..4 colours over a noise; alt: 'up' (moss/snow on up-facing), 'cap' (|normal.z| -> rings),
    'weave' (basket checker), None. One constant ramp: [0, .49] main tones, [.5, 1] alt tones."""
    if name in S.MATS:
        return S.MATS[name]
    m, nt, e = _new(name)
    tc = nt.nodes.new("ShaderNodeTexCoord")
    obj, nrm = tc.outputs["Object"], tc.outputs["Normal"]
    n = _noise(nt, obj, scale, 0.6, seed, stretch)
    if cells:  # leaf tufts: voronoi cells, bright centre -> dark gaps, mixed with the soft noise
        vo = nt.nodes.new("ShaderNodeTexVoronoi"); vo.inputs["Scale"].default_value = cells
        if "Randomness" in vo.inputs:
            vo.inputs["Randomness"].default_value = 1.0
        nt.links.new(obj, vo.inputs["Vector"])
        cellv = _math(nt, "SUBTRACT", 1.0, _math(nt, "MULTIPLY", vo.outputs["Distance"], 1.25))
        n = _math(nt, "ADD", _math(nt, "MULTIPLY", n, 0.4), _math(nt, "MULTIPLY", cellv, 0.62))
    nlo = _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", _math(nt, "MULTIPLY", n, 1.8), 0.4), 0.49)
    nlo = _math(nt, "MINIMUM", _math(nt, "MAXIMUM", nlo, 0.0), 0.489)
    stops = [(i / len(tones) * 0.49, c) for i, c in enumerate(tones)]
    val = nlo
    if alt:
        sep = nt.nodes.new("ShaderNodeSeparateXYZ"); nt.links.new(nrm, sep.inputs[0])
        if alt == "up":
            n2 = _noise(nt, obj, scale * 1.3, 0.8, seed + 3.1)
            mask = _math(nt, "GREATER_THAN", _math(nt, "ADD", sep.outputs[2], _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", n2, 0.5), 1.2)), thr)
            av = _math(nt, "ADD", 0.5, nlo)
        elif alt == "cap":
            mask = _math(nt, "GREATER_THAN", _math(nt, "ABSOLUTE", sep.outputs[2]), thr)
            s2 = nt.nodes.new("ShaderNodeSeparateXYZ"); nt.links.new(obj, s2.inputs[0])
            r = _math(nt, "SQRT", _math(nt, "ADD", _math(nt, "MULTIPLY", s2.outputs[0], s2.outputs[0]), _math(nt, "MULTIPLY", s2.outputs[1], s2.outputs[1])))
            r = _math(nt, "ADD", _math(nt, "MULTIPLY", r, freq), _math(nt, "MULTIPLY", n, 1.5))
            av = _math(nt, "ADD", 0.5, _math(nt, "MULTIPLY", _math(nt, "FRACT", r), 0.49))
        else:  # weave: checker of strands around Z
            s2 = nt.nodes.new("ShaderNodeSeparateXYZ"); nt.links.new(obj, s2.inputs[0])
            ang = _math(nt, "ARCTAN2", s2.outputs[1], s2.outputs[0])
            a = _math(nt, "SINE", _math(nt, "MULTIPLY", ang, 18.0))
            b = _math(nt, "SINE", _math(nt, "MULTIPLY", s2.outputs[2], freq))
            mask = _math(nt, "GREATER_THAN", _math(nt, "MULTIPLY", a, b), 0.0)
            av = _math(nt, "ADD", 0.5, nlo)
        val = _math(nt, "ADD", _math(nt, "MULTIPLY", mask, _math(nt, "SUBTRACT", av, nlo)), nlo)
        at = alt_tones or tones
        stops += [(0.5 + i / len(at) * 0.49, c) for i, c in enumerate(at)]
    cr = _ramp(nt, stops)
    nt.links.new(val, cr.inputs[0]); nt.links.new(cr.outputs[0], e.inputs["Color"])
    return m


def flat(name, rgb):
    return S.mat(name, rgb)


# ------------------------------------------------------------------ palette (natural pigments)
STONE = [(98, 96, 92), (122, 118, 110), (142, 138, 128), (160, 154, 142)]
STONE_WARM = [(120, 104, 86), (146, 128, 104), (170, 150, 122), (188, 170, 140)]
MOSS = [(62, 92, 44), (84, 116, 52), (108, 138, 62)]
LEAF = [(44, 82, 42), (58, 102, 48), (76, 124, 56), (98, 144, 64)]
LEAF_OLIVE = [(72, 92, 62), (94, 114, 74), (118, 136, 88)]
BARK = [(70, 52, 38), (88, 66, 46), (106, 82, 58)]
WOOD = [(150, 108, 66), (170, 126, 80), (188, 146, 96)]
RINGS = [(176, 132, 82), (206, 164, 110), (190, 148, 96), (214, 176, 122)]
CLAY = [(170, 84, 50), (186, 98, 58), (198, 112, 66)]
WICKER = [(150, 116, 64), (176, 140, 82)]
WICKER2 = [(120, 90, 48), (142, 108, 60)]
LINEN = [(206, 194, 166), (222, 212, 186)]
IRON = [(58, 58, 64), (74, 74, 80), (92, 92, 98)]
BRONZE = [(176, 116, 52), (204, 144, 70)]
MARBLE = [(206, 202, 190), (222, 218, 206), (234, 230, 220)]


def mats():
    return dict(
        stone=pm("stone", STONE, 3.0, "up", MOSS, 0.82, seed=1.0),
        stone_bare=pm("stone_bare", STONE, 4.0),
        stone_warm=pm("stone_warm", STONE_WARM, 3.0, "up", MOSS, 0.92, seed=2.0),
        leaf=pm("leaf", [(36, 70, 38), (48, 88, 44), (62, 106, 50), (80, 126, 56), (100, 144, 62)], 3.0, "up",
                [(70, 118, 52), (96, 146, 60), (122, 166, 72)], 0.5, seed=4.0, cells=9.0),
        leaf_dark=pm("leaf_dark", [(26, 50, 34), (34, 64, 40), (44, 78, 46), (56, 92, 52)], 3.0, "up", [(52, 88, 50), (70, 106, 58)], 0.55,
                     seed=28.0, cells=11.0),
        leaf_olive=pm("leaf_olive", [(62, 78, 56), (76, 94, 66), (94, 112, 78), (114, 132, 92)], 3.0, "up",
                      [(118, 136, 96), (140, 156, 112)], 0.55, seed=5.0, cells=12.0),
        bark=pm("bark", BARK, 6.0, stretch=(1, 1, 6), seed=6.0),
        log=pm("log", BARK, 6.0, "cap", RINGS, 0.7, stretch=(1, 1, 6), seed=7.0, alt_kind="cap", freq=40.0),
        log_moss=pm("log_moss", BARK, 6.0, "up", MOSS, 0.55, stretch=(1, 1, 6), seed=8.0),
        wood=pm("wood", WOOD, 5.0, stretch=(8, 1, 1), seed=9.0),
        wood_dark=pm("wood_dark", [(110, 78, 48), (128, 92, 58)], 5.0, stretch=(8, 1, 1), seed=10.0),
        clay=pm("clay", CLAY, 6.0, seed=11.0),
        clay_wet=pm("clay_wet", [(140, 74, 50), (156, 84, 56)], 6.0, seed=12.0),
        wicker=pm("wicker", WICKER, 9.0, "weave", WICKER2, 0.0, seed=13.0, freq=70.0),
        linen=pm("linen", LINEN, 5.0, seed=14.0),
        sack=pm("sack", [(150, 124, 84), (166, 140, 96)], 8.0, seed=15.0),
        iron=pm("iron", IRON, 8.0, seed=16.0),
        bronze=pm("bronze", BRONZE, 8.0, seed=17.0),
        marble=pm("marble", MARBLE, 2.5, "up", [(150, 160, 120), (176, 180, 140)], 0.85, seed=18.0),
        hide=pm("hide", [(140, 100, 64), (160, 118, 78), (178, 136, 94)], 3.0, seed=19.0),
        straw=pm("straw", [(196, 168, 96), (214, 188, 112)], 9.0, stretch=(1, 1, 8), seed=20.0),
        ash=pm("ash", [(70, 64, 62), (96, 90, 84), (40, 34, 32)], 9.0, seed=21.0),
        fern=pm("fern", [(52, 98, 44), (70, 120, 52), (88, 138, 60)], 9.0, seed=22.0),
        grass_blade=pm("grass_blade", [(78, 120, 50), (98, 138, 58), (124, 150, 66)], 5.0, seed=23.0),
        reed=pm("reed", [(110, 130, 64), (136, 148, 76)], 5.0, seed=24.0),
        stem=flat("stem", (70, 112, 48)),
        mush_cap=pm("mush_cap", [(150, 60, 40), (176, 74, 46)], 10.0, "up", [(236, 226, 206)], 0.9, seed=25.0),
        mush_stem=flat("mush_stem", (226, 214, 192)),
        berry=flat("berry", (178, 34, 52)),
        poppy=flat("poppy", (206, 52, 40)),
        chamomile=flat("chamomile", (240, 236, 222)),
        yolk=flat("yolk", (236, 190, 60)),
        cornflower=flat("cornflower", (82, 104, 196)),
        flame=flat("flame", (255, 196, 72)),
        flame2=flat("flame2", (255, 120, 40)),
        hole=flat("hole", (30, 20, 18)),
        grain=pm("grain", [(206, 176, 102), (222, 194, 120)], 30.0, seed=26.0),
        cloth_red=pm("cloth_red", [(150, 46, 36), (170, 56, 42)], 5.0, seed=27.0),
        rope=flat("rope", (176, 150, 100)),
        shadow=flat("shadow", SHADOW),
    )


# ------------------------------------------------------------------ geometry helpers
def link(o):
    bpy.context.scene.collection.objects.link(o)
    return o


def apply_all(o):
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
    o.modifiers.clear()
    o.data = me
    return o


def set_smooth(o, smooth):
    for p in o.data.polygons:
        p.use_smooth = smooth


def displace(o, kind, size, strength, coords="GLOBAL", **kw):
    tex = bpy.data.textures.new(o.name + "_" + kind, kind)
    tex.noise_scale = size
    for k, v in kw.items():
        setattr(tex, k, v)
    d = o.modifiers.new("disp", "DISPLACE")
    d.texture = tex; d.strength = strength; d.texture_coords = coords
    return d


def finish(o, m, smooth=True, loc=(0, 0, 0), yaw=0.0):
    set_smooth(o, smooth)
    o.data.materials.clear(); o.data.materials.append(m)
    o.location = Vector(o.location) + Vector(loc)
    o.rotation_euler.z += math.radians(yaw)
    return o


def rock(name, size, m, loc=(0, 0, 0), seed=0, sharp=0.35, sink=0.15, yaw=0.0, smooth=False, cuts=None):
    """chiselled stone: ico sphere cut by random planes (flat facets, like split rock), slight lumps,
    bottom cut flat. sharp = how deep the cuts go (0 = round, 0.4 = blocky)."""
    import bmesh
    rnd = random.Random(seed * 7919 + 13)
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=3, radius=1.0)
    for v in bm.verts:
        v.co = Vector((v.co.x * size[0], v.co.y * size[1], v.co.z * size[2]))
    s = max(size)
    for _ in range(cuts or rnd.randint(7, 12)):
        nrm = Vector((rnd.gauss(0, 1), rnd.gauss(0, 1), rnd.gauss(0, 1) * 0.8 + 0.25)).normalized()
        ext = abs(nrm.x) * size[0] + abs(nrm.y) * size[1] + abs(nrm.z) * size[2]
        d = ext * (1 - sharp * rnd.uniform(0.35, 1.0))
        geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
        res = bmesh.ops.bisect_plane(bm, geom=geom, plane_co=nrm * d, plane_no=nrm, clear_outer=True)
        edges = [e for e in res["geom_cut"] if isinstance(e, bmesh.types.BMEdge)]
        if edges:
            try:
                bmesh.ops.edgeloop_fill(bm, edges=edges)
            except Exception:  # noqa: BLE001
                bmesh.ops.holes_fill(bm, edges=edges)
    for v in bm.verts:  # gentle lumps so facets are not perfectly flat
        k = 0.04 * s
        v.co += Vector((rnd.uniform(-k, k), rnd.uniform(-k, k), rnd.uniform(-k, k) * 0.5))
    zs = [v.co.z for v in bm.verts]
    cut = min(zs) + (max(zs) - min(zs)) * sink
    bmesh.ops.bisect_plane(bm, geom=bm.verts[:] + bm.edges[:] + bm.faces[:], plane_co=(0, 0, cut), plane_no=(0, 0, -1), clear_outer=True)
    for v in bm.verts:
        v.co.z -= cut
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    o = link(bpy.data.objects.new(name, me))
    return finish(o, m, smooth, loc, yaw)


def box(name, center, size, m, rot=(0, 0, 0), bevel=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1, location=center)
    o = bpy.context.active_object; o.name = name
    o.scale = size
    o.rotation_euler = Euler([math.radians(a) for a in rot])
    if bevel:
        apply_all(o)
        b = o.modifiers.new("bev", "BEVEL"); b.width = bevel; b.segments = 1
        apply_all(o)
    return finish(o, m, False)


def cyl(name, a, b, r0, r1, m, seg=12, smooth=True):
    o = S.cyl(name, a, b, r0, r1, m, None, seg)
    set_smooth(o, smooth)
    return o


def log(name, a, b, r, m, seg=12):
    """wood with rings on the cut ends ('cap' material uses object-space Z = the log axis)"""
    return cyl(name, a, b, r, r * 0.94, m, seg, smooth=True)


def tube(name, pts, r, m, taper=None):
    o = S.tube(name, pts, r, m, None, taper)
    o.data.bevel_resolution = 2
    return o


def ell(name, loc, size, m, rot=(0, 0, 0), seg=16):
    return S.ell(name, loc, size, m, None, rot, seg)


def lathe(name, prof, m, loc=(0, 0, 0), seg=24):
    return S.lathe(name, prof, m, loc, None, seg)


def shadow(rx, ry, loc=(0, 0, 0), M=None):
    bpy.ops.mesh.primitive_circle_add(vertices=32, radius=1, fill_type="NGON", location=(loc[0], loc[1], 0.001))
    o = bpy.context.active_object; o.name = "shadow"
    o.scale = (rx, ry, 1)
    o.data.materials.append(M["shadow"])
    return o


# ------------------------------------------------------------------ nature
def boulder(M, seed=0):
    rock("boulder", (0.9, 0.7, 0.62), M["stone"], seed=seed, sharp=0.3, sink=0.2)
    rock("boulder_b", (0.3, 0.26, 0.2), M["stone"], loc=(0.75, -0.35, 0), seed=seed + 1)
    return 1.1, 0.9


def boulder_split(M, seed=3):
    rock("half_a", (0.55, 0.5, 0.55), M["stone_warm"], loc=(-0.32, 0, 0), seed=seed, sharp=0.25, sink=0.15, yaw=8)
    rock("half_b", (0.5, 0.48, 0.5), M["stone_warm"], loc=(0.36, 0.05, 0), seed=seed + 1, sharp=0.25, sink=0.15, yaw=-12)
    return 0.9, 0.7


def rock_slab(M, seed=5):
    rock("slab", (0.6, 0.45, 0.18), M["stone"], seed=seed, sharp=0.2, sink=0.25, yaw=20)
    return 0.7, 0.55


def loose_stones(M, seed=7):
    rnd = random.Random(seed)
    for i in range(14):
        r = rnd.uniform(0.05, 0.13)
        a = rnd.uniform(0, 6.28); d = rnd.uniform(0, 0.5) ** 0.8
        rock(f"pebble{i}", (r * rnd.uniform(1, 1.5), r, r * rnd.uniform(0.6, 0.9)), M["stone_bare"],
             loc=(math.cos(a) * d, math.sin(a) * d * 0.8, 0), seed=seed * 10 + i, sharp=0.25, sink=0.25, yaw=rnd.uniform(0, 180))
    return 0.65, 0.55


def scree(M, seed=9):
    rnd = random.Random(seed)
    for i in range(26):
        r = rnd.uniform(0.06, 0.2)
        x = rnd.uniform(-0.7, 0.7); y = rnd.uniform(-0.4, 0.4)
        rock(f"scree{i}", (r * 1.3, r, r * 0.7), M["stone_warm"], loc=(x, y, max(0, 0.15 - abs(x) * 0.2) * rnd.random()),
             seed=seed * 10 + i, sharp=0.4, sink=0.2, yaw=rnd.uniform(0, 180))
    return 0.9, 0.6


def bush(M, seed=11, berries=False, olive=False, size=1.0):
    rnd = random.Random(seed)
    m = M["leaf_olive"] if olive else M["leaf"]
    for i in range(3):
        a = rnd.uniform(0, 6.28)
        cyl(f"twig{i}", (0, 0, 0), (math.cos(a) * 0.15 * size, math.sin(a) * 0.15 * size, 0.35 * size), 0.025 * size, 0.012 * size, M["bark"], 6)
    crown("leaves", (0, 0, 0.38 * size), 0.5 * size, m, rnd, n=rnd.randint(7, 10), squash=(0.6, 0.95), size=(0.32, 0.6),
          spread=(0.8, 0.75, 0.45), fringe=True)
    if berries:
        for i in range(22):
            a = rnd.uniform(0, 6.28); u = rnd.uniform(0.2, 1.0)
            x, y = math.cos(a) * 0.45 * u, math.sin(a) * 0.4 * u
            z = 0.25 + 0.45 * math.sqrt(max(0, 1 - u * u)) + 0.05
            ell(f"berry{i}", (x * size, y * size - 0.05, z * size), (0.03 * size,) * 3, M["berry"], seg=8)
    return 0.75 * size, 0.6 * size


def fern(M, seed=13):
    rnd = random.Random(seed)
    for i in range(9):
        a = i / 9 * 6.28 + rnd.uniform(-0.2, 0.2)
        L = rnd.uniform(0.4, 0.55)
        pts = []
        for k in range(6):
            t = k / 5
            pts.append((math.cos(a) * L * t, math.sin(a) * L * t * 0.85, 0.05 + L * (0.9 * t - 0.75 * t * t)))
        tube(f"rachis{i}", pts, 0.008, M["stem"], [1, 1, 0.9, 0.7, 0.5, 0.3])
        for k in range(1, 9):
            t = k / 9
            px = math.cos(a) * L * t; py = math.sin(a) * L * t * 0.85; pz = 0.05 + L * (0.9 * t - 0.75 * t * t)
            w = 0.07 * (1 - t * 0.8)
            for sgn in (1, -1):
                b = a + sgn * 1.57
                ell(f"pinna{i}_{k}", (px + math.cos(b) * w * 0.55, py + math.sin(b) * w * 0.55, pz - 0.01), (w * 0.6, 0.018, 0.008), M["fern"],
                    rot=(0, 0, math.degrees(b)), seg=8)
    return 0.55, 0.5


def grass_tuft(M, seed=15, reed=False):
    rnd = random.Random(seed)
    n = 16 if reed else 22
    for i in range(n):
        a = rnd.uniform(0, 6.28); d = rnd.uniform(0, 0.12)
        h = rnd.uniform(0.5, 0.9) if reed else rnd.uniform(0.22, 0.4)
        lean = rnd.uniform(0.05, 0.12 if reed else 0.18)
        x, y = math.cos(a) * d, math.sin(a) * d
        dx, dy = math.cos(a) * lean, math.sin(a) * lean
        tube(f"blade{i}", [(x, y, 0), (x + dx * 0.3, y + dy * 0.3, h * 0.5), (x + dx, y + dy, h)], 0.014 if reed else 0.012,
             M["reed"] if reed else M["grass_blade"], [1, 0.8, 0.1])
        if reed and i % 4 == 0:
            cyl(f"cattail{i}", (x + dx * 0.9, y + dy * 0.9, h * 0.8), (x + dx, y + dy, h * 0.95), 0.022, 0.022, M["wood_dark"], 8)
    return 0.35, 0.3


def flowers(M, seed=17):
    rnd = random.Random(seed)
    cols = ["poppy", "chamomile", "cornflower", "poppy", "chamomile"]
    for i in range(14):
        a = rnd.uniform(0, 6.28); d = rnd.uniform(0, 0.3)
        x, y = math.cos(a) * d, math.sin(a) * d * 0.8
        h = rnd.uniform(0.2, 0.38)
        tube(f"fstem{i}", [(x, y, 0), (x + 0.02, y, h * 0.6), (x + 0.03, y + 0.01, h)], 0.007, M["stem"])
        c = cols[i % len(cols)]
        ell(f"petals{i}", (x + 0.03, y + 0.01, h), (0.04, 0.04, 0.018), M[c], seg=10)
        if c == "chamomile":
            ell(f"eye{i}", (x + 0.03, y + 0.01, h + 0.015), (0.016, 0.016, 0.01), M["yolk"], seg=8)
    for i in range(10):
        a = rnd.uniform(0, 6.28); d = rnd.uniform(0, 0.3)
        tube(f"leafb{i}", [(math.cos(a) * d, math.sin(a) * d, 0), (math.cos(a) * (d + 0.1), math.sin(a) * (d + 0.1), 0.12)], 0.012, M["grass_blade"], [1, 0.1])
    return 0.4, 0.35


def mushrooms(M, seed=19):
    rnd = random.Random(seed)
    for i in range(5):
        x, y = rnd.uniform(-0.12, 0.12), rnd.uniform(-0.1, 0.1)
        h = rnd.uniform(0.06, 0.14); r = rnd.uniform(0.04, 0.07)
        cyl(f"mstem{i}", (x, y, 0), (x, y, h), r * 0.35, r * 0.3, M["mush_stem"], 8)
        ell(f"mcap{i}", (x, y, h), (r, r, r * 0.6), M["mush_cap"], seg=12)
    return 0.25, 0.2


def branch_shape(M, name, a, length, z, rnd, depth=2, r=0.035, yaw=None):
    yaw = rnd.uniform(0, 6.28) if yaw is None else yaw
    pts = []
    for k in range(5):
        t = k / 4
        pts.append((a[0] + math.cos(yaw) * length * t + math.sin(t * 5) * 0.03, a[1] + math.sin(yaw) * length * t, z * (1 - t * 0.5)))
    tube(name, pts, r, M["bark"], [1, 0.9, 0.75, 0.6, 0.3])
    if depth:
        for j in range(2):
            t = rnd.uniform(0.3, 0.8)
            p = pts[int(t * 4)]
            branch_shape(M, f"{name}_{j}", p, length * rnd.uniform(0.3, 0.5), p[2] + 0.03, rnd, depth - 1, r * 0.55, yaw + rnd.choice((-1, 1)) * rnd.uniform(0.5, 0.9))


def fallen_branch(M, seed=21):
    rnd = random.Random(seed)
    branch_shape(M, "branch", (-0.5, 0.1, 0), 1.1, 0.05, rnd, 2, 0.04, yaw=-0.25)
    return 0.7, 0.45


def brushwood(M, seed=23):
    rnd = random.Random(seed)
    for i in range(9):
        a = rnd.uniform(0, 3.14)
        L = rnd.uniform(0.7, 1.0)
        z = 0.03 + i * 0.025
        tube(f"stick{i}", [(-math.cos(a) * L / 2, -math.sin(a) * L / 2 * 0.6, z), (math.cos(a) * L / 2, math.sin(a) * L / 2 * 0.6, z + rnd.uniform(-0.02, 0.05))],
             rnd.uniform(0.018, 0.03), M["bark"], [1, 0.7])
    return 0.6, 0.45


def fallen_log(M, seed=25):
    o = log("trunk", (-1.0, 0, 0.17), (1.0, 0.1, 0.17), 0.17, M["log"], 14)
    o2 = log("trunk_moss", (-0.98, 0, 0.175), (0.98, 0.1, 0.175), 0.168, M["log_moss"], 14)  # moss skin on top
    o2.scale = (1.01, 1.01, 1.0)
    cyl("stub", (0.3, 0.05, 0.3), (0.38, -0.1, 0.48), 0.04, 0.025, M["bark"], 8)
    cyl("stub2", (-0.5, 0.02, 0.32), (-0.55, 0.12, 0.45), 0.035, 0.02, M["bark"], 8)
    mushrooms(M, seed)  # a few at its foot
    return 1.15, 0.5


def stump(M, seed=27):
    log("stump", (0, 0, 0), (0, 0, 0.38), 0.26, M["log"], 16)
    rnd = random.Random(seed)
    for i in range(5):
        a = i / 5 * 6.28 + rnd.uniform(-0.3, 0.3)
        tube(f"root{i}", [(math.cos(a) * 0.15, math.sin(a) * 0.15, 0.2), (math.cos(a) * 0.32, math.sin(a) * 0.32, 0.06), (math.cos(a) * 0.48, math.sin(a) * 0.48, 0.0)],
             0.08, M["bark"], [1, 0.7, 0.3])
    return 0.55, 0.5


# ------------------------------------------------------------------ trees (branching skeleton + leaf clumps)
def clump(name, c, r, m, squash=0.85, lumps=0.14, rot=(0, 0, 0), stretch=(1, 1, 1), subdiv=4):
    """one leafy mass: multi-scale displacement = big lobes, tufts, leaf-cluster bumps"""
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=subdiv, radius=r, location=c)
    o = bpy.context.active_object; o.name = name
    o.scale = (stretch[0], stretch[1], squash * stretch[2]); o.rotation_euler = Euler(rot)
    apply_all(o)
    displace(o, "CLOUDS", 0.55 * r, lumps * r * 2.0, noise_depth=1)
    displace(o, "CLOUDS", 0.2 * r, 0.12 * r, noise_depth=0)
    displace(o, "VORONOI", 0.09 * r, 0.09 * r)
    apply_all(o)
    return finish(o, m, True)


def crown(name, c, R, m, rnd, n=7, squash=(0.6, 1.0), size=(0.35, 0.65), spread=(0.75, 0.75, 0.5), fringe=True):
    """a crown = many clumps of different sizes and shapes around c (silhouette breaks up, gaps show sky)"""
    c = Vector(c)
    for k in range(n):
        u = Vector((rnd.uniform(-1, 1), rnd.uniform(-1, 1), rnd.uniform(-0.6, 1)))
        if u.length > 1:
            u.normalize()
        off = Vector((u.x * spread[0], u.y * spread[1], u.z * spread[2])) * R
        rr = R * rnd.uniform(*size) * (1.15 - 0.3 * u.length)
        clump(f"{name}_{k}", tuple(c + off), rr, m, rnd.uniform(*squash), rnd.uniform(0.12, 0.2),
              rot=(rnd.uniform(-0.4, 0.4), rnd.uniform(-0.4, 0.4), rnd.uniform(0, 6.28)),
              stretch=(rnd.uniform(0.85, 1.25), rnd.uniform(0.85, 1.2), 1))
    if fringe:  # small hanging tufts along the lower rim
        for k in range(max(2, n // 2)):
            a = rnd.uniform(0, 6.28)
            p = c + Vector((math.cos(a) * R * 0.85, math.sin(a) * R * 0.8, -R * rnd.uniform(0.2, 0.45)))
            clump(f"{name}_f{k}", tuple(p), R * rnd.uniform(0.18, 0.3), m, rnd.uniform(0.6, 0.9), 0.2, subdiv=3)


def limb(M, name, a, direction, length, r, depth, rnd, ends, wobble=0.12, rise=0.35):
    d = Vector(direction).normalized()
    pts = [Vector(a)]
    for k in range(1, 5):
        t = k / 4
        jit = Vector((rnd.uniform(-1, 1), rnd.uniform(-1, 1), rnd.uniform(-0.3, 0.6))) * wobble * length
        pts.append(Vector(a) + d * length * t + jit * (0.3 + t) * 0.5)
    tube(name, [tuple(p) for p in pts], r, M["bark"], [1, 0.85, 0.7, 0.55, 0.4])
    end = pts[-1]
    if depth == 0:
        ends.append((end, length))
        return
    n = rnd.choice((2, 2, 3))
    for j in range(n):
        ang = rnd.uniform(0, 6.28)
        side = Vector((math.cos(ang), math.sin(ang), 0))
        nd = (d * 0.6 + side * 0.55 + Vector((0, 0, rise))).normalized()
        start = pts[rnd.choice((2, 3, 4))]
        limb(M, f"{name}_{j}", start, nd, length * rnd.uniform(0.55, 0.75), r * 0.55, depth - 1, rnd, ends, wobble, rise)


def shell_crown(name, center, radii, m, rnd, n=40, rr=(0.45, 0.7), zcut=-0.45, lumps=0.07, fill=0.82, squash=(0.8, 1.0)):
    """cohesive crown: one solid core + round leaf lobes spread evenly (Fibonacci) over an ellipsoid shell.
    Gives the scalloped silhouette of a hand-drawn pixel tree instead of random blobs."""
    c = Vector(center); R = Vector(radii)
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=4, radius=1, location=tuple(c))
    core = bpy.context.active_object; core.name = name + "_core"
    core.scale = tuple(R * fill)
    apply_all(core); displace(core, "CLOUDS", 0.5 * min(radii), 0.06 * min(radii), noise_depth=0); apply_all(core)
    finish(core, m, True)
    ga = math.pi * (3 - math.sqrt(5))
    k = 0
    for i in range(n):
        z = 1 - 2 * (i + 0.5) / n
        if z < zcut:
            continue
        r = math.sqrt(1 - z * z); th = ga * i + rnd.uniform(-0.15, 0.15)
        p = Vector((math.cos(th) * r, math.sin(th) * r, z))
        pos = c + Vector((p.x * R.x, p.y * R.y, p.z * R.z)) * rnd.uniform(0.8, 0.9)
        size = min(radii) * rnd.uniform(*rr)
        clump(f"{name}_{k}", tuple(pos), size, m, rnd.uniform(*squash), lumps,
              rot=(0, 0, rnd.uniform(0, 6.28)), stretch=(rnd.uniform(0.95, 1.12), rnd.uniform(0.95, 1.12), 1), subdiv=3)
        k += 1


def trunk_path(base, top, bend, rnd):
    pts = []
    for k in range(6):
        t = k / 5
        pts.append(Vector(base).lerp(Vector(top), t) + Vector((math.sin(t * 3.1) * bend[0], math.sin(t * 2.3) * bend[1], 0)))
    return pts


def tree(M, kind="oak", seed=61):
    rnd = random.Random(seed)
    bark = M["bark"]
    if kind == "cypress":
        tube("trunk", [(0, 0, 0), (0, 0, 1.0)], 0.14, bark, [1.2, 1])
        # flame: lobes over a tall ellipsoid that narrows to the tip
        for i, (z, r) in enumerate(((1.4, 0.55), (2.3, 0.62), (3.2, 0.58), (4.1, 0.48), (4.9, 0.34), (5.6, 0.2))):
            shell_crown(f"cy{i}", (0, 0, z), (r, r * 0.92, 0.62), M["leaf_dark"], rnd, n=18, rr=(0.42, 0.6), zcut=-0.6, fill=0.85,
                        squash=(1.0, 1.25))
        return 0.7, 0.6
    if kind == "spruce":
        tube("trunk", [(0, 0, 0), (0, 0, 5.8)], 0.18, bark, [1, 0.2])
        for i in range(6):
            t = i / 5
            z = 1.2 + t * 4.0; r = 1.6 * (1 - t) ** 0.95 + 0.25
            k = max(5, int(14 * (1 - t)) + 5)
            for j in range(k):  # drooping skirt of lobes
                a = j / k * 6.28 + i * 0.5
                p = (math.cos(a) * r * 0.8, math.sin(a) * r * 0.8, z - 0.15 * r)
                clump(f"sk{i}_{j}", p, 0.42 * (0.6 + 0.6 * (1 - t)), M["leaf_dark"], 0.7, 0.07, rot=(0, 0, a), stretch=(1.25, 1, 1), subdiv=3)
            cyl(f"cone{i}", (0, 0, z - 0.3 * r), (0, 0, z + 0.9), r * 0.85, 0.1, M["leaf_dark"], 16)
        return 1.4, 1.2
    if kind == "pine":  # Mediterranean stone pine: tall bare bent trunk, flat umbrella crown
        pts = trunk_path((0, 0, 0), (0.6, 0.2, 4.4), (0.35, 0.15), rnd)
        tube("trunk", [tuple(p) for p in pts], 0.24, bark, [1.2, 1, 0.9, 0.8, 0.7, 0.6])
        top = pts[-1]
        for j in range(4):
            a = j / 4 * 6.28 + 0.5
            tube(f"limb{j}", [tuple(top + Vector((0, 0, -0.4))), tuple(top + Vector((math.cos(a) * 1.3, math.sin(a) * 1.1, 0.35)))], 0.09, bark, [1, 0.5])
        shell_crown("umb", tuple(top + Vector((0, 0, 0.75))), (2.4, 2.1, 0.75), M["leaf_dark"], rnd, n=46, rr=(0.55, 0.8), zcut=-0.35, fill=0.85,
                    squash=(0.75, 0.95))
        return 1.6, 1.3
    olive = kind == "olive"
    if olive:  # gnarled short trunk splitting in two leaders, two-three silver cloud masses
        pts = trunk_path((0, 0, 0), (0.15, 0.0, 1.1), (0.25, 0.18), rnd)
        tube("trunk", [tuple(p) for p in pts], 0.3, bark, [1.4, 1.1, 1, 0.95, 0.9, 0.85])
        top = pts[-1]
        masses = [((-0.9, 0.1, 2.5), (1.25, 1.1, 0.8)), ((0.9, 0.2, 2.8), (1.3, 1.15, 0.85)), ((0.0, 0.5, 3.3), (1.1, 1.0, 0.7))]
        for j, (cpos, rad) in enumerate(masses):
            tube(f"lead{j}", [tuple(top), tuple(top.lerp(Vector(cpos), 0.5) + Vector((0, 0, 0.2))), tuple(Vector(cpos) - Vector((0, 0, 0.4)))],
                 0.14, bark, [1, 0.8, 0.5])
            shell_crown(f"ol{j}", cpos, rad, M["leaf_olive"], rnd, n=20, rr=(0.38, 0.75), zcut=-0.5, fill=0.8, squash=(0.75, 0.9))
        return 1.6, 1.3
    # oak: straight trunk, a few limbs into one big rounded crown with a slightly flat bottom
    pts = trunk_path((0, 0, 0), (0.1, 0.05, 2.6), (0.1, 0.06), rnd)
    tube("trunk", [tuple(p) for p in pts], 0.3, bark, [1.35, 1.05, 1, 0.95, 0.9, 0.85])
    for i in range(4):  # root flare
        a = i / 4 * 6.28 + 0.4
        tube(f"root{i}", [(math.cos(a) * 0.12, math.sin(a) * 0.12, 0.4), (math.cos(a) * 0.45, math.sin(a) * 0.45, 0.0)], 0.14, bark, [1, 0.4])
    top = pts[-1]
    for j in range(4):
        a = j / 4 * 6.28 + 0.3
        tube(f"limb{j}", [tuple(top - Vector((0, 0, 0.5))), tuple(top + Vector((math.cos(a) * 1.0, math.sin(a) * 0.9, 0.9)))], 0.13, bark, [1, 0.5])
    shell_crown("oak", tuple(top + Vector((0, 0, 1.55))), (2.0, 1.85, 1.65), M["leaf"], rnd, n=42, rr=(0.5, 0.72), zcut=-0.55, fill=0.76)
    return 1.6, 1.3


# ------------------------------------------------------------------ stations
def workbench(M, seed=0):
    box("top", (0, 0, 0.76), (1.6, 0.6, 0.08), M["wood"], bevel=0.01)
    for x in (-0.7, 0.7):
        for y in (-0.22, 0.22):
            box("leg", (x, y, 0.36), (0.08, 0.08, 0.72), M["wood_dark"])
        box("stretch", (x, 0, 0.18), (0.06, 0.5, 0.05), M["wood_dark"])
    box("shelf", (0, 0, 0.18), (1.4, 0.44, 0.04), M["wood_dark"])
    # tools: mallet, adze, plank, shavings
    cyl("mallet_h", (0.2, 0.05, 0.82), (0.5, 0.0, 0.82), 0.015, 0.015, M["wood_dark"], 8)
    log("mallet", (0.5, -0.07, 0.86), (0.5, 0.07, 0.86), 0.05, M["log"], 10)
    box("plank", (-0.35, 0.05, 0.82), (0.7, 0.18, 0.03), M["wood"], rot=(0, 0, 6))
    cyl("adze_h", (-0.1, -0.2, 0.82), (0.1, -0.15, 0.82), 0.014, 0.014, M["wood_dark"], 8)
    box("adze_b", (0.11, -0.15, 0.83), (0.03, 0.08, 0.04), M["bronze"])
    box("board", (0.0, 0.0, 0.25), (1.0, 0.25, 0.06), M["wood"], rot=(0, 0, 4))
    return 0.95, 0.5


def chopping_block(M, seed=29):
    log("block", (0, 0, 0), (0, 0, 0.45), 0.24, M["log"], 14)
    cyl("axe_h", (0.05, 0.0, 0.45), (0.42, 0.05, 0.72), 0.02, 0.02, M["wood_dark"], 8)
    box("axe_b", (0.04, 0.0, 0.47), (0.05, 0.14, 0.1), M["iron"], rot=(0, -36, 0))
    rnd = random.Random(seed)
    for i in range(4):
        a = rnd.uniform(0, 6.28)
        box(f"split{i}", (math.cos(a) * 0.45, math.sin(a) * 0.4, 0.05), (0.4, 0.09, 0.08), M["wood"], rot=(0, 0, math.degrees(a) + 90))
    return 0.6, 0.5


def anvil(M, seed=31):
    log("anvil_log", (0, 0, 0), (0, 0, 0.5), 0.26, M["log"], 14)
    box("anvil_body", (0, 0, 0.6), (0.36, 0.16, 0.16), M["iron"], bevel=0.015)
    box("anvil_waist", (0, 0, 0.52), (0.2, 0.12, 0.06), M["iron"])
    cyl("horn", (0.18, 0, 0.62), (0.36, 0, 0.64), 0.07, 0.005, M["iron"], 10)
    cyl("hammer_h", (-0.12, 0.05, 0.7), (-0.1, 0.32, 0.72), 0.014, 0.014, M["wood_dark"], 8)
    box("hammer_b", (-0.12, 0.04, 0.71), (0.12, 0.05, 0.05), M["iron"])
    box("tongs", (0.5, 0.3, 0.02), (0.5, 0.04, 0.02), M["iron"], rot=(0, 0, 30))
    box("ingot", (-0.4, -0.25, 0.03), (0.18, 0.08, 0.05), M["bronze"], rot=(0, 0, 15))
    shadow(0.4, 0.35, M=M)
    return 0.65, 0.5


def potters_wheel(M, seed=33):
    rock("wbase", (0.3, 0.3, 0.12), M["stone_bare"], seed=seed, sharp=0.1, sink=0.3)
    cyl("kick", (0, 0, 0.1), (0, 0, 0.16), 0.36, 0.36, M["wood"], 24)
    cyl("shaft", (0, 0, 0.16), (0, 0, 0.5), 0.03, 0.03, M["wood_dark"], 8)
    cyl("head", (0, 0, 0.5), (0, 0, 0.55), 0.22, 0.22, M["wood"], 24)
    lathe("pot", [(0.0, 0.55), (0.08, 0.55), (0.12, 0.62), (0.11, 0.72), (0.07, 0.77), (0.08, 0.8), (0.0, 0.8)], M["clay_wet"])
    box("stool", (0, 0.55, 0.22), (0.3, 0.26, 0.05), M["wood"])
    for x in (-0.11, 0.11):
        box("sleg", (x, 0.55, 0.1), (0.04, 0.2, 0.2), M["wood_dark"])
    for i, (x, y) in enumerate(((-0.5, -0.1), (-0.55, 0.15))):
        lathe(f"dry{i}", [(0.0, 0.0), (0.07, 0.0), (0.1, 0.08), (0.08, 0.16), (0.06, 0.18), (0.0, 0.18)], M["clay"], loc=(x, y, 0))
    return 0.75, 0.6


def loom(M, seed=35):
    """warp-weighted loom of antiquity: two leaning uprights, cloth beam, warp threads, clay weights"""
    lean = 0.28
    for x in (-0.6, 0.6):
        cyl("upright", (x, -0.1, 0), (x, 0.1 + lean, 1.75), 0.045, 0.04, M["wood_dark"], 8)
    log("beam", (-0.72, 0.1 + lean * 0.97, 1.7), (0.72, 0.1 + lean * 0.97, 1.7), 0.06, M["log"], 12)
    log("cloth_roll", (-0.55, 0.09 + lean * 0.95, 1.62), (0.55, 0.09 + lean * 0.95, 1.62), 0.075, M["cloth_red"], 12)
    log("heddle", (-0.66, 0.0, 1.05), (0.66, 0.0, 1.05), 0.022, M["wood"], 8)
    for x in (-0.66, 0.66):
        box("fork", (x, 0.02, 1.05), (0.04, 0.12, 0.03), M["wood_dark"])
    woven_top, woven_bot = 1.58, 1.2
    zb = 0.35
    box("woven", (0, 0.06 + lean * 0.78, (woven_top + woven_bot) / 2), (1.08, 0.012, woven_top - woven_bot), M["cloth_red"], rot=(-9, 0, 0))
    rnd = random.Random(seed)
    for i in range(19):
        x = -0.54 + i * 0.06
        yt = 0.04 + lean * 0.68
        tube(f"warp{i}", [(x, yt, woven_bot), (x, -0.02, zb + 0.1)], 0.004, M["linen"])
        lathe(f"weight{i}", [(0.0, 0.0), (0.035, 0.0), (0.028, 0.09), (0.0, 0.1)], M["clay"], loc=(x, -0.03 + rnd.uniform(-0.01, 0.01), zb - 0.02 + rnd.uniform(-0.02, 0.02)), seg=6)
    lathe("basket_wool", [(0.0, 0.0), (0.16, 0.0), (0.2, 0.18), (0.0, 0.18)], M["wicker"], loc=(0.85, -0.25, 0))
    ell("wool", (0.85, -0.25, 0.19), (0.17, 0.17, 0.07), M["linen"], seg=12)
    return 0.95, 0.7


def quern(M, seed=37):
    rock("qbase", (0.42, 0.42, 0.22), M["stone_bare"], seed=seed, sharp=0.08, sink=0.4)
    cyl("lower", (0, 0, 0.12), (0, 0, 0.24), 0.3, 0.28, M["stone_bare"], 24)
    cyl("upper", (0, 0, 0.24), (0, 0, 0.36), 0.28, 0.27, M["stone_bare"], 24)
    cyl("eye", (0, 0, 0.36), (0, 0, 0.365), 0.06, 0.06, M["hole"], 12)
    cyl("handle", (0.2, 0, 0.36), (0.2, 0, 0.6), 0.022, 0.02, M["wood_dark"], 8)
    ell("flour", (0, -0.2, 0.13), (0.22, 0.1, 0.03), M["linen"], seg=12)
    ell("sack", (0.45, 0.25, 0.25), (0.2, 0.17, 0.27), M["sack"], seg=16)
    ell("sack_neck", (0.45, 0.25, 0.53), (0.07, 0.07, 0.07), M["sack"], seg=10)
    lathe("grain_bowl", [(0.0, 0.0), (0.12, 0.0), (0.18, 0.1), (0.0, 0.08)], M["wood"], loc=(-0.45, 0.15, 0))
    ell("grain", (-0.45, 0.15, 0.085), (0.15, 0.15, 0.02), M["grain"], seg=12)
    return 0.7, 0.5


def hearth(M, seed=39):
    rnd = random.Random(seed)
    for i in range(10):
        a = i / 10 * 6.28
        rock(f"ring{i}", (0.12, 0.1, 0.1), M["stone_bare"], loc=(math.cos(a) * 0.42, math.sin(a) * 0.36, 0), seed=seed * 10 + i, sharp=0.2, sink=0.2,
             yaw=math.degrees(a))
    ell("ashbed", (0, 0, 0.0), (0.33, 0.28, 0.03), M["ash"], seg=16)
    for i, a in enumerate((0.3, 2.4, 4.4)):
        log(f"fwood{i}", (math.cos(a) * 0.32, math.sin(a) * 0.28, 0.04), (math.cos(a) * 0.02, math.sin(a) * 0.02, 0.2), 0.045, M["log"], 10)
    for i in range(5):
        a = rnd.uniform(0, 6.28); d = rnd.uniform(0, 0.08)
        h = rnd.uniform(0.25, 0.42)
        o = cyl(f"flame{i}", (math.cos(a) * d, math.sin(a) * d, 0.05), (math.cos(a) * d * 1.5, math.sin(a) * d * 1.5, h), 0.08, 0.0, M["flame2" if i % 2 else "flame"], 8)
        o.pass_index = 1
    return 0.6, 0.5


def clay_oven(M, seed=41):
    lathe("oven", [(0.0, 0.0), (0.55, 0.0), (0.56, 0.2), (0.48, 0.45), (0.3, 0.62), (0.1, 0.68), (0.0, 0.68)], M["clay"], seg=28)
    lathe("plinth", [(0.0, 0.0), (0.62, 0.0), (0.62, 0.06), (0.0, 0.06)], M["stone_bare"], seg=28)
    ell("mouth", (0, -0.5, 0.22), (0.2, 0.08, 0.17), M["hole"], seg=14)
    cyl("vent", (0.0, 0.05, 0.6), (0.0, 0.05, 0.72), 0.06, 0.05, M["clay"], 10)
    box("peel", (0.5, -0.45, 0.4), (0.06, 0.05, 0.8), M["wood_dark"], rot=(0, 18, 20))
    for i in range(3):
        log(f"ow{i}", (-0.75, -0.2 + i * 0.12, 0.05), (-0.35, -0.22 + i * 0.12, 0.05), 0.05, M["log"], 10)
    return 0.85, 0.65


def drying_rack(M, seed=43):
    for x in (-0.6, 0.6):
        cyl("aframe", (x, -0.3, 0), (x, 0, 1.3), 0.03, 0.025, M["wood_dark"], 8)
        cyl("aframe2", (x, 0.3, 0), (x, 0, 1.3), 0.03, 0.025, M["wood_dark"], 8)
    cyl("bar", (-0.7, 0, 1.28), (0.7, 0, 1.28), 0.025, 0.025, M["wood_dark"], 8)
    o = box("hide", (0, -0.01, 0.85), (0.9, 0.02, 0.8), M["hide"])
    displace(o, "CLOUDS", 0.3, 0.04)
    for x in (-0.45, 0.45):
        cyl("tie", (x, 0, 1.25), (x, 0, 1.26), 0.03, 0.03, M["rope"], 6)
    box("hide2", (0.1, 0.0, 1.29), (0.7, 0.32, 0.02), M["hide"], rot=(0, 0, 0))
    return 0.8, 0.5


# ------------------------------------------------------------------ items
def amphorae(M, seed=45):
    for i, (x, y, yaw) in enumerate(((-0.25, 0.05, 0), (0.1, 0.15, 40))):
        lathe(f"amph{i}", [(0.0, 0.0), (0.04, 0.0), (0.06, 0.06), (0.17, 0.28), (0.18, 0.4), (0.14, 0.52), (0.06, 0.6), (0.05, 0.7), (0.065, 0.74), (0.0, 0.74)],
              M["clay"], loc=(x, y, 0))
        for s in (1, -1):
            tube(f"handle{i}", [(x + s * 0.05, y, 0.68), (x + s * 0.14, y, 0.68), (x + s * 0.15, y, 0.56), (x + s * 0.12, y, 0.5)], 0.016, M["clay"])
    o = lathe("amph_lying", [(0.0, 0.0), (0.04, 0.0), (0.06, 0.06), (0.17, 0.28), (0.18, 0.4), (0.14, 0.52), (0.06, 0.6), (0.05, 0.7), (0.065, 0.74), (0.0, 0.74)],
              M["clay"], loc=(0.45, -0.2, 0.17))
    o.rotation_euler = Euler((0, math.radians(-80), math.radians(-20)))
    lathe("pithos", [(0.0, 0.0), (0.12, 0.0), (0.3, 0.3), (0.34, 0.6), (0.26, 0.85), (0.2, 0.9), (0.22, 0.95), (0.0, 0.95)], M["clay"], loc=(-0.75, 0.3, 0), seg=28)
    return 1.0, 0.6


def baskets(M, seed=47):
    lathe("basket", [(0.0, 0.0), (0.16, 0.0), (0.22, 0.24), (0.21, 0.26), (0.0, 0.25)], M["wicker"], loc=(-0.25, 0, 0))
    ell("apples", (-0.25, 0, 0.25), (0.18, 0.18, 0.06), M["berry"], seg=12)
    lathe("basket2", [(0.0, 0.0), (0.24, 0.0), (0.27, 0.12), (0.26, 0.13), (0.0, 0.12)], M["wicker"], loc=(0.25, 0.1, 0))
    tube("bhandle", [(0.0, 0.1, 0.12), (0.25, 0.1, 0.4), (0.5, 0.1, 0.12)], 0.015, M["wicker"])
    ell("fish", (0.25, 0.1, 0.13), (0.2, 0.06, 0.03), M["stone_bare"], seg=10)
    return 0.6, 0.4


def sacks(M, seed=49):
    for i, (x, y, s) in enumerate(((-0.25, 0.1, 1.0), (0.18, 0.12, 0.9), (0.0, -0.18, 0.8))):
        ell(f"sack{i}", (x, y, 0.27 * s), (0.22 * s, 0.18 * s, 0.28 * s), M["sack"], seg=16)
        ell(f"neck{i}", (x, y, 0.55 * s), (0.07 * s, 0.07 * s, 0.06 * s), M["sack"], seg=10)
        cyl(f"tie{i}", (x, y, 0.5 * s), (x, y, 0.52 * s), 0.06 * s, 0.06 * s, M["rope"], 8)
    return 0.55, 0.45


def firewood_stack(M, seed=51):
    for row in range(4):
        n = 6 - (row % 2)
        for k in range(n):
            x = -0.5 + k * 0.2 + (0.1 if row % 2 else 0)
            log(f"fw{row}_{k}", (x, -0.3, 0.08 + row * 0.15), (x, 0.3, 0.08 + row * 0.15), 0.08, M["log"], 8)
    for x in (-0.68, 0.68):
        cyl("post", (x, 0, 0), (x, 0, 0.75), 0.04, 0.035, M["wood_dark"], 8)
    return 0.8, 0.5


def column_ruin(M, seed=53):
    def drum(name, loc, r, h, rot):
        bpy.ops.mesh.primitive_cylinder_add(vertices=40, radius=r, depth=h, location=(0, 0, 0))
        o = bpy.context.active_object; o.name = name
        for v in o.data.vertices:  # flutes: every other column of vertices pushed in
            if abs(v.co.z) < h / 2 - 1e-4 or True:
                ang = math.atan2(v.co.y, v.co.x)
                k = round(ang / (2 * math.pi / 40))
                if k % 2 and (v.co.x ** 2 + v.co.y ** 2) > (r * 0.9) ** 2:
                    v.co.x *= 0.9; v.co.y *= 0.9
        o.location = loc; o.rotation_euler = Euler([math.radians(a) for a in rot])
        return finish(o, M["marble"], False)
    o = drum("standing", (0, 0.1, 0.45), 0.26, 0.9, (0, 0, 0))
    bpy.context.view_layer.objects.active = o
    top = [v for v in o.data.vertices if v.co.z > 0.4]
    rnd = random.Random(seed)
    for v in top:
        v.co.z += rnd.uniform(-0.12, 0.05) - 0.05 * math.cos(math.atan2(v.co.y, v.co.x))
    drum("lying", (0.7, -0.15, 0.24), 0.24, 0.55, (0, 90, 25))
    box("capital", (-0.6, -0.15, 0.1), (0.6, 0.6, 0.2), M["marble"], rot=(0, 0, 18), bevel=0.02)
    rock("chunk", (0.14, 0.12, 0.1), M["marble"], loc=(-0.15, -0.45, 0), seed=seed, sharp=0.3)
    grass_tuft(M, seed)
    return 1.0, 0.65


# ------------------------------------------------------------------ rendering
CATALOG = [
    # (key, label, builder, kwargs, section)
    ("boulder", "Валун", boulder, {}, "stone"),
    ("boulder_split", "Расколотый валун", boulder_split, {}, "stone"),
    ("rock_slab", "Плита", rock_slab, {}, "stone"),
    ("loose_stones", "Россыпь камней", loose_stones, {}, "stone"),
    ("scree", "Осыпь", scree, {}, "stone"),
    ("column_ruin", "Руина колонны", column_ruin, {}, "stone"),
    ("oak", "Дуб", tree, {"kind": "oak"}, "trees"),
    ("olive", "Олива", tree, {"kind": "olive", "seed": 63}, "trees"),
    ("cypress", "Кипарис", tree, {"kind": "cypress", "seed": 65}, "trees"),
    ("pine", "Пиния", tree, {"kind": "pine", "seed": 67}, "trees"),
    ("spruce", "Ель", tree, {"kind": "spruce", "seed": 69}, "trees"),
    ("bush", "Куст", bush, {}, "plants"),
    ("bush_berry", "Ягодный куст", bush, {"berries": True, "seed": 12}, "plants"),
    ("bush_olive", "Маквис (олив.)", bush, {"olive": True, "seed": 14, "size": 0.8}, "plants"),
    ("fern", "Папоротник", fern, {}, "plants"),
    ("grass_tuft", "Пучок травы", grass_tuft, {}, "plants"),
    ("reeds", "Тростник", grass_tuft, {"reed": True, "seed": 16}, "plants"),
    ("flowers", "Полевые цветы", flowers, {}, "plants"),
    ("mushrooms", "Грибы", mushrooms, {}, "plants"),
    ("fallen_branch", "Упавшая ветка", fallen_branch, {}, "wood"),
    ("brushwood", "Хворост", brushwood, {}, "wood"),
    ("fallen_log", "Бревно во мху", fallen_log, {}, "wood"),
    ("stump", "Пень", stump, {}, "wood"),
    ("firewood", "Поленница", firewood_stack, {}, "wood"),
    ("workbench", "Верстак", workbench, {}, "stations"),
    ("chopping_block", "Колода с топором", chopping_block, {}, "stations"),
    ("anvil", "Наковальня", anvil, {}, "stations"),
    ("potters_wheel", "Гончарный круг", potters_wheel, {}, "stations"),
    ("loom", "Ткацкий станок", loom, {}, "stations"),
    ("quern", "Жернов", quern, {}, "stations"),
    ("hearth", "Очаг", hearth, {}, "stations"),
    ("clay_oven", "Глиняная печь", clay_oven, {}, "stations"),
    ("drying_rack", "Сушилка шкур", drying_rack, {}, "stations"),
    ("amphorae", "Амфоры, пифос", amphorae, {}, "items"),
    ("baskets", "Корзины", baskets, {}, "items"),
    ("sacks", "Мешки", sacks, {}, "items"),
]


def camera_fit(objs, ppm, margin=0.15, yaw_cam=0.0, extra=()):
    """ortho camera at PITCH looking north, framing the projected bounding box of objs"""
    sc = bpy.context.scene
    p = math.radians(PITCH)
    rot = Euler((math.radians(90 - PITCH), 0, math.radians(yaw_cam)))
    R = rot.to_matrix()
    right, up, fwd = R @ Vector((1, 0, 0)), R @ Vector((0, 1, 0)), R @ Vector((0, 0, -1))
    xs, ys, ctr = [], [], Vector((0, 0, 0)); n = 0
    bpy.context.view_layer.update()
    for o in objs:
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            xs.append(w.dot(right)); ys.append(w.dot(up)); ctr += w; n += 1
    for w in extra:
        xs.append(w.dot(right)); ys.append(w.dot(up))
    x0, x1, y0, y1 = min(xs) - margin, max(xs) + margin, min(ys) - margin, max(ys) + margin
    W, H = x1 - x0, y1 - y0
    cen = right * (x0 + x1) / 2 + up * (y0 + y1) / 2
    cam = bpy.data.cameras.new("cam"); cam.type = "ORTHO"; cam.ortho_scale = max(W, H)
    cam.clip_start = 0.1; cam.clip_end = 200
    o = bpy.data.objects.new("cam", cam); sc.collection.objects.link(o)
    o.rotation_euler = rot
    o.location = cen - fwd * 50
    sc.camera = o
    sc.render.resolution_x = max(8, round(W * ppm)); sc.render.resolution_y = max(8, round(H * ppm))
    sc.render.resolution_percentage = 100
    return o


def sun_for(cam):
    """sun matching the pixelizer key light L (camera space) -> world"""
    L = Vector((-0.55, 0.62, 0.56)).normalized()
    bpy.context.view_layer.update()
    wl = cam.matrix_world.to_3x3() @ L
    ld = bpy.data.lights.new("sun", "SUN"); ld.energy = math.pi; ld.angle = math.radians(1.0)
    so = bpy.data.objects.new("sun", ld); bpy.context.scene.collection.objects.link(so)
    so.rotation_euler = wl.to_track_quat("Z", "Y").to_euler()
    return so


def ovr(kind, near=40.0, far=60.0, ao_dist=0.35):
    name = f"ovr_{kind}"
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    o = nt.nodes.new("ShaderNodeOutputMaterial")
    if kind == "lit":
        d = nt.nodes.new("ShaderNodeBsdfDiffuse"); d.inputs["Color"].default_value = (1, 1, 1, 1)
        nt.links.new(d.outputs[0], o.inputs[0])
        return m
    e = nt.nodes.new("ShaderNodeEmission"); nt.links.new(e.outputs[0], o.inputs[0])
    if kind == "normal":
        g = nt.nodes.new("ShaderNodeNewGeometry")
        vt = nt.nodes.new("ShaderNodeVectorTransform"); vt.vector_type = "NORMAL"; vt.convert_from = "WORLD"; vt.convert_to = "CAMERA"
        mp = nt.nodes.new("ShaderNodeVectorMath"); mp.operation = "MULTIPLY_ADD"
        mp.inputs[1].default_value = (0.5, 0.5, 0.5); mp.inputs[2].default_value = (0.5, 0.5, 0.5)
        nt.links.new(g.outputs["Normal"], vt.inputs["Vector"]); nt.links.new(vt.outputs[0], mp.inputs[0]); nt.links.new(mp.outputs[0], e.inputs[0])
    elif kind == "depth":
        cd = nt.nodes.new("ShaderNodeCameraData"); mr = nt.nodes.new("ShaderNodeMapRange")
        mr.inputs["From Min"].default_value = near; mr.inputs["From Max"].default_value = far
        nt.links.new(cd.outputs["View Z Depth"], mr.inputs["Value"]); nt.links.new(mr.outputs[0], e.inputs[0])
    elif kind == "ao":
        ao = nt.nodes.new("ShaderNodeAmbientOcclusion"); ao.samples = 16; ao.inputs["Distance"].default_value = ao_dist
        nt.links.new(ao.outputs["AO"], e.inputs["Color"])
    elif kind == "glow":
        oi = nt.nodes.new("ShaderNodeObjectInfo"); nt.links.new(oi.outputs["Object Index"], e.inputs["Color"])
    return m


def render_passes(path, ao_dist=0.35):
    sc = bpy.context.scene
    vl = sc.view_layers[0]
    vl.use_pass_object_index = True
    sc.render.dither_intensity = 0.0  # 8-bit dither noise would flip light bands pixel by pixel
    for kind in ("albedo", "normal", "depth", "ao", "glow", "lit"):
        vl.material_override = None if kind == "albedo" else ovr(kind, ao_dist=ao_dist)
        sc.cycles.samples = {"ao": 64, "lit": 32}.get(kind, 1)
        sc.cycles.max_bounces = 0
        sc.render.image_settings.color_mode = "BW" if kind in ("depth", "ao", "glow", "lit") else "RGBA"
        sc.render.image_settings.color_depth = "16" if kind == "depth" else "8"
        sc.view_settings.view_transform = "Raw" if kind in ("depth", "normal", "lit") else "Standard"
        sc.render.filepath = f"{path}_{kind}.png"
        bpy.ops.render.render(write_still=True)
    vl.material_override = None
    sc.render.image_settings.color_mode = "RGBA"; sc.render.image_settings.color_depth = "8"
    sc.view_settings.view_transform = "Standard"


def build_one(key, builder, kw, yaw=0.0, with_shadow=True):
    S.reset(); S.MATS.clear()
    M = mats()
    rx, ry = builder(M, **kw)
    objs = [o for o in bpy.context.scene.objects if o.type in ("MESH", "CURVE")]
    if yaw:
        root = bpy.data.objects.new("root", None); bpy.context.scene.collection.objects.link(root)
        for o in objs:
            o.parent = root
        root.rotation_euler.z = math.radians(yaw)
    if with_shadow:
        for o in [o for o in bpy.context.scene.objects if o.name.startswith("shadow")]:
            bpy.data.objects.remove(o)
        objs = [o for o in bpy.context.scene.objects if o.type in ("MESH", "CURVE")]
        catcher(M)
    return objs


def sun_dir_world():
    rot = Euler((math.radians(90 - PITCH), 0, 0)).to_matrix()
    return (rot @ Vector((-0.55, 0.62, 0.56))).normalized()


def catcher(M, size=30.0):
    """ground plane in the shadow colour: the pixelizer keeps only the part in cast shadow / contact AO"""
    bpy.ops.mesh.primitive_plane_add(size=size, location=(0, 0, 0.0))
    g = bpy.context.active_object; g.name = "catcher"
    g.data.materials.append(M["shadow"])
    return g


def shadow_points(objs):
    """where the sun throws each bounding-box corner onto the ground (to frame the cast shadow)"""
    sd = sun_dir_world()
    pts = []
    bpy.context.view_layer.update()
    for o in objs:
        for c in o.bound_box:
            w = o.matrix_world @ Vector(c)
            pts.append(w - sd * (w.z / max(sd.z, 0.2)))
    return pts


def catalog(out, ppm=64):
    only = os.environ.get("LR_ONLY", "")
    for key, label, builder, kw, sec in CATALOG:
        if only and key not in only.split(","):
            continue
        objs = build_one(key, builder, kw)
        cam = camera_fit(objs, 32 if sec == "trees" else ppm, extra=shadow_points(objs))
        sun_for(cam)
        render_passes(os.path.join(out, key), ao_dist=1.0 if sec == "trees" else 0.35)
        print("done", key, bpy.context.scene.render.resolution_x, bpy.context.scene.render.resolution_y, flush=True)


def turn(out, ppm=64):
    for key in os.environ.get("LR_TURN", "workbench,loom,boulder").split(","):
        row = next(c for c in CATALOG if c[0] == key)
        for yaw in (0, 90, 180, 270):
            objs = build_one(key, row[2], row[3], yaw)
            cam = camera_fit(objs, ppm, margin=0.3, extra=shadow_points(objs))
            sun_for(cam)
            render_passes(os.path.join(out, f"turn_{key}_{yaw}"))


# ------------------------------------------------------------------ glade: everything in context, game scale
def ground_mat():
    m, nt, e = _new("ground")
    tc = nt.nodes.new("ShaderNodeTexCoord"); obj = tc.outputs["Object"]
    n = _noise(nt, obj, 1.6, 3.0, 2.0)
    patch = _noise(nt, obj, 0.35, 2.0, 7.0)
    s2 = nt.nodes.new("ShaderNodeSeparateXYZ"); nt.links.new(obj, s2.inputs[0])
    # a trodden path: |y - 0.9 sin(0.35 x)| < 0.55 (+ noise on the edge)
    wig = _math(nt, "MULTIPLY", _math(nt, "SINE", _math(nt, "MULTIPLY", s2.outputs[0], 0.35)), 0.9)
    dist = _math(nt, "ABSOLUTE", _math(nt, "SUBTRACT", _math(nt, "SUBTRACT", s2.outputs[1], wig), -0.6))
    edge = _math(nt, "ADD", dist, _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", n, 0.5), 0.9))
    path = _math(nt, "LESS_THAN", edge, 0.55)
    # yard of beaten earth around the workshop corner (x > 1.5, y > 1)
    dx = _math(nt, "SUBTRACT", s2.outputs[0], 3.2); dy = _math(nt, "SUBTRACT", s2.outputs[1], 2.0)
    r = _math(nt, "SQRT", _math(nt, "ADD", _math(nt, "MULTIPLY", dx, dx), _math(nt, "MULTIPLY", dy, _math(nt, "MULTIPLY", dy, 1.6))))
    yard = _math(nt, "LESS_THAN", _math(nt, "ADD", r, _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", n, 0.5), 1.2)), 2.4)
    bare = _math(nt, "MAXIMUM", path, yard)
    lush = _math(nt, "GREATER_THAN", patch, 0.56)
    g = _math(nt, "MULTIPLY", _math(nt, "MINIMUM", _math(nt, "MAXIMUM", _math(nt, "MULTIPLY", _math(nt, "SUBTRACT", n, 0.3), 1.3), 0), 0.99), 0.24)
    val = _math(nt, "ADD", g, _math(nt, "MULTIPLY", lush, 0.25))      # 0..0.49 grass (dry/lush)
    val = _math(nt, "ADD", _math(nt, "MULTIPLY", bare, _math(nt, "SUBTRACT", _math(nt, "ADD", 0.5, g), val)), val)  # 0.5.. earth
    stops = [(0.0, (92, 118, 52)), (0.08, (104, 130, 56)), (0.16, (118, 140, 62)),
             (0.25, (74, 112, 46)), (0.33, (86, 124, 50)), (0.41, (100, 136, 56)),
             (0.5, (128, 104, 72)), (0.58, (142, 116, 80)), (0.66, (154, 128, 90))]
    cr = _ramp(nt, stops)
    nt.links.new(val, cr.inputs[0]); nt.links.new(cr.outputs[0], e.inputs["Color"])
    return m


def place(builder, M, loc, yaw=0.0, **kw):
    before = set(bpy.context.scene.objects)
    builder(M, **kw)
    new = [o for o in bpy.context.scene.objects if o not in before and not o.name.startswith("shadow")]
    for o in list(bpy.context.scene.objects):
        if o not in before and o.name.startswith("shadow"):
            bpy.data.objects.remove(o)
    root = bpy.data.objects.new("grp", None); bpy.context.scene.collection.objects.link(root)
    for o in new:
        o.parent = root
    root.location = loc; root.rotation_euler.z = math.radians(yaw)
    return new


def import_pawn(path, loc, yaw=0.0):
    before = set(bpy.context.scene.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in bpy.context.scene.objects if o not in before]
    for o in new:
        if o.type == "MESH":
            me = o.data
            attr = me.color_attributes[0].name if len(me.color_attributes) else None
            for i, ms in enumerate(me.materials):
                base = None
                if ms and ms.use_nodes:
                    for nd in ms.node_tree.nodes:
                        if nd.type == "BSDF_PRINCIPLED":
                            base = tuple(nd.inputs["Base Color"].default_value)
                m2 = bpy.data.materials.new(f"pawn_{o.name}_{i}"); m2.use_nodes = True
                nt = m2.node_tree
                for nd in list(nt.nodes):
                    nt.nodes.remove(nd)
                em = nt.nodes.new("ShaderNodeEmission"); out = nt.nodes.new("ShaderNodeOutputMaterial")
                nt.links.new(em.outputs[0], out.inputs[0])
                if attr:
                    at = nt.nodes.new("ShaderNodeVertexColor"); at.layer_name = attr
                    nt.links.new(at.outputs["Color"], em.inputs["Color"])
                elif base:
                    em.inputs["Color"].default_value = base
                me.materials[i] = m2
    tops = [o for o in new if o.parent is None]
    for o in tops:
        o.location = Vector(loc); o.rotation_euler.z += math.radians(yaw)
    return new


def glade(out, ppm=32):
    S.reset(); S.MATS.clear()
    M = mats()
    W, D = 15.0, 10.0
    bpy.ops.mesh.primitive_plane_add(size=1, location=(0, 0, 0))
    g = bpy.context.active_object; g.name = "ground"
    for v in g.data.vertices:  # metres in object space (the ground material draws the path in metres)
        v.co.x *= W + 4; v.co.y *= D + 12
    sub = g.modifiers.new("sub", "SUBSURF"); sub.subdivision_type = "SIMPLE"; sub.levels = 7; sub.render_levels = 7
    displace(g, "CLOUDS", 2.5, 0.25)
    apply_all(g)
    g.data.materials.append(ground_mat())
    P = lambda b, x, y, yaw=0.0, **kw: place(b, M, (x, y, 0), yaw, **kw)  # noqa: E731
    # back: rocky edge of the wood
    P(boulder, -5.6, 3.6, 20); P(scree, -3.6, 4.2, 0); P(rock_slab, -6.4, 1.4, 50)
    P(bush, -4.2, 2.8, 0, seed=31); P(bush, 5.8, 4.0, 0, seed=33, berries=True); P(bush, -2.6, 4.4, 30, seed=35, size=0.8)
    P(bush, 6.6, -3.2, 0, seed=37, olive=True, size=0.8); P(fern, -6.4, -0.6, 0); P(fern, -5.6, -1.4, 40, seed=39)
    P(fallen_log, -1.0, 3.8, 8); P(stump, 1.6, 4.2, 0); P(mushrooms, 2.1, 3.7, 0, seed=41)
    P(column_ruin, -5.4, -3.6, 15)
    P(tree, -6.9, 2.0, 0, kind="cypress", seed=65); P(tree, -3.4, 5.4, 0, kind="olive", seed=63); P(tree, 6.6, 5.6, 0, kind="oak", seed=61); P(tree, 0.6, 6.2, 0, kind="spruce", seed=69); P(tree, -1.8, 7.4, 0, kind="pine", seed=67)
    # path-side clutter
    P(loose_stones, -2.2, -0.4, 0, seed=43); P(fallen_branch, 0.6, -3.4, 25); P(brushwood, -3.4, -3.8, 10)
    P(boulder_split, 4.8, -3.8, 0); P(loose_stones, 2.6, -4.0, 0, seed=45)
    rnd = random.Random(5)
    for i in range(30):
        x, y = rnd.uniform(-7, 7), rnd.uniform(-4.6, 4.6)
        if abs(y - 0.9 * math.sin(0.35 * x) + 0.6) < 0.8 or (x > 1 and y > 0.4 and x < 6 and y < 3.6):
            continue
        b = rnd.choice((grass_tuft, grass_tuft, flowers, grass_tuft))
        P(b, x, y, rnd.uniform(0, 360), seed=100 + i)
    P(grass_tuft, -6.8, 2.4, 0, reed=True, seed=77)
    # the yard: stations and items
    P(workbench, 3.0, 2.9, 0); P(chopping_block, 1.4, 1.6, 0); P(firewood_stack, 5.2, 3.2, 0)
    P(hearth, 3.3, 1.3, 0); P(loom, 1.4, 3.5, 0); P(potters_wheel, 5.4, 1.4, 0); P(quern, 4.6, 0.3, 0)
    P(amphorae, 6.6, 2.2, 0); P(baskets, 2.2, 0.3, 0); P(sacks, 6.2, 0.6, 0); P(clay_oven, 6.6, -0.9, 0)
    P(drying_rack, -0.4, 2.4, 0); P(anvil, 0.2, 0.9, 0)
    pawns = []
    for f, x, y in (("pawn_f.glb", 2.6, 0.9), ("pawn_m.glb", -1.4, -0.9)):
        p = os.path.join(os.path.dirname(__file__), "..", "..", "..", "content", "models3d", f)
        if os.path.exists(p):
            try:
                pawns += import_pawn(p, (x, y, 0.02))
            except Exception as ex:  # noqa: BLE001
                print("pawn import failed", ex)
    # frame the ground rectangle only
    bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0, 0.9))
    corners = bpy.context.active_object; corners.name = "frame"
    corners.scale = (W - 1.0, D - 1.0, 0.2)
    corners.location = (0, 0.6, 0.1)
    top = bpy.data.objects.new("top", None)  # keep tree crowns at the back inside the frame
    bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 5.0, 4.4))
    tb = bpy.context.active_object; tb.scale = (W - 1.0, 0.1, 0.2); tb.hide_render = True
    corners.hide_render = True
    cam = camera_fit([corners, tb], ppm, margin=0.0)
    sun_for(cam)
    render_passes(os.path.join(out, "glade"), ao_dist=0.6)


if __name__ == "__main__":
    out = sys.argv[-2] if sys.argv[-1] in ("catalog", "glade", "turn") else sys.argv[-1]
    mode = sys.argv[-1] if sys.argv[-1] in ("catalog", "glade", "turn") else "catalog"
    os.makedirs(out, exist_ok=True)
    {"catalog": catalog, "glade": glade, "turn": turn}[mode](out)
