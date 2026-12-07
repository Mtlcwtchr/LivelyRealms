"""LR-246 probe: RimWorld-like 3D pawns/animals/props built from code in Blender (bpy), rendered as a
G-buffer (albedo, camera normal, depth) at game pixel size; pixel shading is done in pixelize.py.

  python scene.py out_dir      (needs `pip install bpy`; runs headless, Cycles CPU)

Models are rigid parts on pivots (puppet rig, like RimWorld/Don't Starve): no skinning needed, every
animation is a few angles per frame. Clothes are shells parented to the body parts they cover.
"""
import math
import os
import sys

import bpy
from mathutils import Euler, Vector

OUT = sys.argv[-1] if len(sys.argv) > 1 else "/tmp/pa/g"
PX_PER_M = 32
PITCH = 38  # camera pitch below horizon, degrees (north-faced oblique view)


# ------------------------------------------------------------------ scene helpers
def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.device = "CPU"
    sc.cycles.samples = 1
    sc.cycles.use_denoising = False
    sc.cycles.max_bounces = 0
    sc.cycles.pixel_filter_type = "BOX"
    sc.cycles.filter_width = 0.01
    sc.render.film_transparent = True
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_mode = "RGBA"
    sc.render.image_settings.color_depth = "8"
    sc.view_settings.view_transform = "Standard"
    sc.view_settings.look = "None"
    sc.world = bpy.data.worlds.new("w")
    return sc


MATS = {}


def mat(name, rgb):
    if name in MATS:
        return MATS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    e = nt.nodes.new("ShaderNodeEmission")
    lin = [((c / 255 + 0.055) / 1.055) ** 2.4 if c > 10 else c / 255 / 12.92 for c in rgb]  # sRGB -> linear
    e.inputs["Color"].default_value = (*lin, 1)
    o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(e.outputs[0], o.inputs[0])
    MATS[name] = m
    return m


def world_of(o):
    """world position of a pivot at build time (all rotations are still zero)"""
    v = Vector((0, 0, 0))
    while o is not None:
        v += o.location
        o = o.parent
    return v


def attach(o, parent):
    if parent:
        o.location = o.location - world_of(parent)
        o.parent = parent


def pivot(name, loc, parent=None):
    e = bpy.data.objects.new(name, None)
    bpy.context.scene.collection.objects.link(e)
    e.location = loc
    attach(e, parent)
    return e


def _finish(o, m, parent, smooth=True):
    if smooth:
        for p in o.data.polygons:
            p.use_smooth = True
    o.data.materials.append(m)
    attach(o, parent)
    return o


def ell(name, loc, size, m, parent=None, rot=(0, 0, 0), seg=24):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=seg, ring_count=seg // 2, radius=1, location=loc)
    o = bpy.context.active_object
    o.name = name
    o.scale = size
    o.rotation_euler = Euler([math.radians(a) for a in rot])
    return _finish(o, m, parent)


def cyl(name, a, b, r0, r1, m, parent=None, seg=16):
    a = Vector(a); b = Vector(b)
    d = b - a
    bpy.ops.mesh.primitive_cone_add(vertices=seg, radius1=r0, radius2=r1, depth=d.length, location=(a + b) / 2)
    o = bpy.context.active_object
    o.name = name
    o.rotation_euler = d.to_track_quat("Z", "Y").to_euler()
    return _finish(o, m, parent)


def tube(name, pts, r, m, parent=None, taper=None):
    """curve through points with bevel: horns, tails, handles"""
    cu = bpy.data.curves.new(name, "CURVE")
    cu.dimensions = "3D"
    cu.bevel_depth = r
    cu.bevel_resolution = 3
    sp = cu.splines.new("POLY")
    sp.points.add(len(pts) - 1)
    for i, p in enumerate(pts):
        w = 1.0 if taper is None else taper[i]
        sp.points[i].co = (*p, 1)
        sp.points[i].radius = w
    o = bpy.data.objects.new(name, cu)
    bpy.context.scene.collection.objects.link(o)
    o.data.materials.append(m)
    attach(o, parent)
    return o


def lathe(name, prof, m, loc=(0, 0, 0), parent=None, seg=24):
    """profile [(r, z), ...] spun around Z (screw modifier, applied)"""
    me = bpy.data.meshes.new(name)
    verts = [(r, 0, z) for r, z in prof]
    me.from_pydata(verts, [(i, i + 1) for i in range(len(verts) - 1)], [])
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    o.location = loc
    s = o.modifiers.new("s", "SCREW")
    s.steps = seg; s.render_steps = seg
    s.use_smooth_shade = True
    s.use_merge_vertices = True
    return _finish(o, m, parent, smooth=False)


# ------------------------------------------------------------------ models
SKIN = (222, 160, 120)
HAIR = (70, 42, 28)
LINEN = (226, 214, 186)
TRIM = (168, 52, 36)
BELT = (110, 70, 40)
WOOD = (140, 96, 58)
BRONZE = (196, 140, 66)
EYE = (30, 24, 28)


def pawn(root):
    """RimWorld-like chibi: big head, short legs; returns pivots to animate"""
    sk = mat("skin", SKIN)
    P = {}
    P["hips"] = pivot("hips", (0, 0, 0.42), root)
    for side, x in (("l", 0.09), ("r", -0.09)):
        hip = pivot("hip_" + side, (x, 0, 0.42), root)
        cyl("leg_" + side, (x, 0, 0.42), (x, 0, 0.06), 0.065, 0.055, sk, hip)
        ell("foot_" + side, (x, -0.04, 0.04), (0.06, 0.1, 0.04), mat("sandal", BELT), hip)
        P["hip_" + side] = hip
    P["torso"] = torso = pivot("torso", (0, 0, 0.42), root)
    ell("body", (0, 0, 0.66), (0.17, 0.12, 0.26), sk, torso)
    for side, x in (("l", 0.21), ("r", -0.21)):
        sh = pivot("shoulder_" + side, (x, 0, 0.84), torso)
        cyl("arm_" + side, (x, 0, 0.84), (x * 1.18, -0.02, 0.56), 0.055, 0.048, sk, sh)
        ell("hand_" + side, (x * 1.18, -0.02, 0.53), (0.05, 0.05, 0.05), sk, sh)
        P["shoulder_" + side] = sh
    neck = pivot("neck", (0, 0, 0.92), torso)
    P["neck"] = neck
    ell("head", (0, 0, 1.12), (0.21, 0.19, 0.21), sk, neck)
    ell("hair", (0, 0.06, 1.18), (0.222, 0.19, 0.19), mat("hair", HAIR), neck)
    ell("fringe", (0, -0.08, 1.27), (0.17, 0.1, 0.07), mat("hair", HAIR), neck)
    for x in (0.075, -0.075):
        ell("eye", (x, -0.18, 1.1), (0.03, 0.015, 0.04), mat("eye", EYE), neck)
    ell("nose", (0, -0.2, 1.06), (0.025, 0.02, 0.03), sk, neck)
    return P


def chiton(P):
    li = mat("linen", LINEN)
    t = P["torso"]
    ell("chiton_top", (0, 0, 0.67), (0.185, 0.135, 0.25), li, t)
    lathe("chiton_skirt", [(0.0, 0.62), (0.16, 0.6), (0.2, 0.45), (0.25, 0.2), (0.24, 0.18), (0.0, 0.18)], li, parent=P["hips"])
    lathe("chiton_hem", [(0.248, 0.21), (0.252, 0.18)], mat("trim", TRIM), parent=P["hips"])
    lathe("belt", [(0.175, 0.62), (0.178, 0.58)], mat("belt", BELT), parent=t)
    for side, x in (("l", 0.21), ("r", -0.21)):  # short sleeves
        ell("sleeve_" + side, (x, 0, 0.8), (0.075, 0.075, 0.09), li, P["shoulder_" + side])


def spear(P):
    h = P["shoulder_r"]
    cyl("spear_shaft", (-0.23, 0.05, 0.25), (-0.23, -0.15, 1.75), 0.018, 0.018, mat("wood", WOOD), h)
    cyl("spear_head", (-0.23, -0.15, 1.75), (-0.23, -0.17, 1.92), 0.04, 0.0, mat("bronze", BRONZE), h)


def quadruped(root, s):
    """goat / cow from parts. s = species params (metres, colours)"""
    coat = mat(s["name"] + "_coat", s["coat"])
    P = {}
    L, H, leg = s["len"], s["h"], s["leg"]
    body_z = leg + H * 0.45
    P["body"] = body = pivot("body", (0, 0, body_z), root)
    ell("torso", (0, 0, body_z), (s["w"], L / 2, H / 2), coat, body)
    if s.get("belly"):
        ell("belly", (0, 0.02, body_z - H * 0.18), (s["w"] * 0.92, L * 0.42, H * 0.36), mat(s["name"] + "_belly", s["belly"]), body)
    for i, (x, y) in enumerate(((s["w"] * 0.6, -L * 0.33), (-s["w"] * 0.6, -L * 0.33), (s["w"] * 0.6, L * 0.33), (-s["w"] * 0.6, L * 0.33))):
        hip = pivot(f"hip{i}", (x, y, leg + H * 0.15), root)
        cyl(f"leg{i}", (x, y, leg + H * 0.2), (x, y, leg * 0.5), s["leg_r"] * 1.3, s["leg_r"] * 0.85, coat, hip)
        cyl(f"shin{i}", (x, y, leg * 0.52), (x, y, 0.05), s["leg_r"] * 0.85, s["leg_r"] * 0.7, coat, hip)
        cyl(f"hoof{i}", (x, y, 0.06), (x, y, 0.0), s["leg_r"] * 0.8, s["leg_r"] * 0.85, mat("hoof", (50, 38, 34)), hip)
        P[f"hip{i}"] = hip
    nb = Vector((0, -L * 0.42, body_z + H * 0.15))
    P["neck"] = neck = pivot("neck", tuple(nb), body)
    hd = nb + Vector((0, -s["neck"] * 0.55, s["neck"] * 0.8))
    cyl("neckm", tuple(nb), tuple(hd), H * 0.3, H * 0.22, coat, neck)
    ell("head", tuple(hd + Vector((0, -0.02, 0))), (s["head"] * 0.6, s["head"] * 0.75, s["head"] * 0.6), coat, neck)
    sn = hd + Vector((0, -s["head"] * 0.75, -s["head"] * 0.35))
    ell("muzzle", tuple(sn), (s["head"] * 0.42, s["head"] * 0.45, s["head"] * 0.4), mat(s["name"] + "_muzzle", s.get("muzzle", s["coat"])), neck)
    for x in (1, -1):
        ell("eye", tuple(hd + Vector((x * s["head"] * 0.45, -s["head"] * 0.4, s["head"] * 0.15))), (0.015, 0.015, 0.02), mat("eye", EYE), neck)
        ell("ear", tuple(hd + Vector((x * s["head"] * 0.65, s["head"] * 0.1, s["head"] * 0.3))), (s["head"] * 0.35, 0.03, 0.06), coat, neck,
            rot=(0, x * s.get("ear_tilt", 20), 0))
        if s.get("horns") == "goat":
            b = hd + Vector((x * 0.04, 0.0, s["head"] * 0.5))
            tube("horn", [tuple(b), tuple(b + Vector((x * 0.03, 0.08, 0.1))), tuple(b + Vector((x * 0.05, 0.2, 0.08))), tuple(b + Vector((x * 0.06, 0.24, 0.0)))],
                 0.025, mat("horn", (200, 180, 140)), neck, taper=[1, 0.8, 0.5, 0.2])
        if s.get("horns") == "cow":
            b = hd + Vector((x * s["head"] * 0.45, 0.02, s["head"] * 0.45))
            tube("horn", [tuple(b), tuple(b + Vector((x * 0.14, 0.0, 0.02))), tuple(b + Vector((x * 0.22, -0.04, 0.14)))],
                 0.035, mat("horn", (225, 210, 170)), neck, taper=[1, 0.7, 0.25])
    tb = Vector((0, L * 0.5, body_z + H * 0.2))
    tube("tail", [tuple(tb), tuple(tb + Vector((0, 0.06, -0.05))), tuple(tb + Vector((0, 0.08, -s["tail"])))], 0.025, coat, body, taper=[1, 0.8, 1.6 if s["name"] == "cow" else 0.6])
    if s.get("spots"):
        sp = mat(s["name"] + "_spot", s["spots"])
        ell("spot1", (s["w"] * 0.3, -L * 0.1, body_z + H * 0.1), (s["w"] * 0.75, L * 0.18, H * 0.38), sp, body)
        ell("spot2", (-s["w"] * 0.4, L * 0.2, body_z + H * 0.05), (s["w"] * 0.65, L * 0.15, H * 0.4), sp, body)
    return P


GOAT = dict(name="goat", len=0.8, h=0.42, w=0.2, leg=0.36, leg_r=0.035, neck=0.22, head=0.13, coat=(132, 82, 50), belly=(226, 210, 180),
            muzzle=(226, 210, 180), spots=(232, 220, 196), horns="goat", tail=0.06, ear_tilt=35)
COW = dict(name="cow", len=1.4, h=0.72, w=0.36, leg=0.55, leg_r=0.07, neck=0.28, head=0.22, coat=(168, 82, 44), muzzle=(222, 190, 160),
           horns="cow", tail=0.55, ear_tilt=10)


def amphora(root):
    c = mat("clay", (196, 104, 56))
    prof = [(0.0, 0.0), (0.07, 0.0), (0.06, 0.04), (0.11, 0.12), (0.19, 0.3), (0.2, 0.42), (0.16, 0.55), (0.08, 0.62), (0.065, 0.7), (0.08, 0.74),
            (0.07, 0.75), (0.055, 0.72), (0.0, 0.72)]
    lathe("amphora", prof, c, parent=root)
    lathe("band", [(0.2, 0.43), (0.205, 0.36), (0.19, 0.3)], mat("glaze", (40, 26, 22)), parent=root)
    for x in (1, -1):
        tube("handle", [(x * 0.07, 0, 0.68), (x * 0.16, 0, 0.7), (x * 0.18, 0, 0.6), (x * 0.15, 0, 0.53)], 0.018, c, root)


# ------------------------------------------------------------------ camera, passes, render
def camera(frame_px, size_m, target_z):
    sc = bpy.context.scene
    cam = bpy.data.cameras.new("cam")
    cam.type = "ORTHO"
    cam.ortho_scale = size_m
    o = bpy.data.objects.new("cam", cam)
    sc.collection.objects.link(o)
    p = math.radians(PITCH)
    d = 10
    o.location = (0, -d * math.cos(p), target_z + d * math.sin(p))
    o.rotation_euler = Euler((math.radians(90 - PITCH), 0, 0))
    sc.camera = o
    sc.render.resolution_x = frame_px
    sc.render.resolution_y = frame_px
    sc.render.resolution_percentage = 100
    return o


def override(kind):
    """material that emits camera-space normal or depth as colour"""
    m = bpy.data.materials.get("ovr_" + kind)
    if m:
        return m
    m = bpy.data.materials.new("ovr_" + kind)
    m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    e = nt.nodes.new("ShaderNodeEmission"); o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(e.outputs[0], o.inputs[0])
    if kind == "normal":
        g = nt.nodes.new("ShaderNodeNewGeometry")
        vt = nt.nodes.new("ShaderNodeVectorTransform")
        vt.vector_type = "NORMAL"; vt.convert_from = "WORLD"; vt.convert_to = "CAMERA"
        mp = nt.nodes.new("ShaderNodeVectorMath"); mp.operation = "MULTIPLY_ADD"
        mp.inputs[1].default_value = (0.5, 0.5, 0.5); mp.inputs[2].default_value = (0.5, 0.5, 0.5)
        nt.links.new(g.outputs["Normal"], vt.inputs["Vector"]); nt.links.new(vt.outputs[0], mp.inputs[0]); nt.links.new(mp.outputs[0], e.inputs[0])
    else:
        cd = nt.nodes.new("ShaderNodeCameraData")
        mr = nt.nodes.new("ShaderNodeMapRange")
        mr.inputs["From Min"].default_value = 8.0; mr.inputs["From Max"].default_value = 12.0
        nt.links.new(cd.outputs["View Z Depth"], mr.inputs["Value"]); nt.links.new(mr.outputs[0], e.inputs[0])
    return m


def render_passes(path):
    sc = bpy.context.scene
    vl = sc.view_layers[0]
    for kind in ("albedo", "normal", "depth"):
        vl.material_override = None if kind == "albedo" else override(kind)
        sc.render.filepath = f"{path}_{kind}.png"
        bpy.ops.render.render(write_still=True)
    vl.material_override = None


DIRS = {"S": 0, "E": 90, "N": 180, "W": 270}  # model yaw so it faces S (camera), E, N, W


def walk_pawn(P, t):
    a = math.sin(t * 2 * math.pi)
    P["hip_l"].rotation_euler = Euler((math.radians(28 * a), 0, 0))
    P["hip_r"].rotation_euler = Euler((math.radians(-28 * a), 0, 0))
    P["shoulder_l"].rotation_euler = Euler((math.radians(-24 * a), 0, 0))
    P["shoulder_r"].rotation_euler = Euler((math.radians(10 * a), 0, 0))
    P["torso"].location.z = 0.42 + 0.015 * abs(math.cos(t * 2 * math.pi))
    P["neck"].rotation_euler = Euler((math.radians(2 * a), 0, 0))


def walk_quad(P, t, graze=False):
    a = math.sin(t * 2 * math.pi)
    for i, ph in enumerate((0, math.pi, math.pi, 0)):
        P[f"hip{i}"].rotation_euler = Euler((math.radians(22 * math.sin(t * 2 * math.pi + ph)), 0, 0))
    P["neck"].rotation_euler = Euler((math.radians(-55 if graze else 4 * a), 0, 0))


def shoot(name, build, anim, frames, size_m, frame_px, target_z, out):
    reset(); MATS.clear()
    root = pivot("root", (0, 0, 0))
    P = build(root)
    camera(frame_px, size_m, target_z)
    for d, yaw in DIRS.items():
        root.rotation_euler = Euler((0, 0, math.radians(yaw)))
        for f in range(frames):
            if anim:
                anim(P, f / frames)
            render_passes(os.path.join(out, f"{name}_{d}_{f}"))


def main():
    os.makedirs(OUT, exist_ok=True)
    only = os.environ.get("LR_ONLY", "")

    def pawn_full(root):
        P = pawn(root); chiton(P); spear(P); return P
    jobs = [
        ("pawn", pawn_full, walk_pawn, 4, 2.0, 64, 0.75),
        ("goat", lambda r: quadruped(r, GOAT), walk_quad, 4, 2.0, 64, 0.45),
        ("cow", lambda r: quadruped(r, COW), walk_quad, 4, 3.0, 96, 0.7),
        ("amphora", amphora, None, 1, 1.0, 32, 0.4),
    ]
    for j in jobs:
        if not only or j[0] in only.split(","):
            shoot(*j, OUT)


def main2():
    os.makedirs(OUT, exist_ok=True)
    global PX_PER_M
    jobs = [
        ("pawn2", pawn2, walk_pawn2, 4, 1.6, 64, 0.8),
        ("goat2", lambda r: quadruped2(r, GOAT), walk_quad, 4, 2.0, 64, 0.45),
        ("cow2", lambda r: quadruped2(r, COW), walk_quad, 4, 3.0, 96, 0.7),
    ]
    only = os.environ.get("LR_ONLY", "")
    for j in jobs:
        if not only or j[0] in only.split(","):
            shoot(*j, OUT)



# ------------------------------------------------------------------ v2: sculpted blobs (metaballs -> voxel remesh -> smooth)
def blob(name, elements, m, parent=None, voxel=0.012, smooth=6, res=0.02):
    """elements: [(type, (x,y,z), radius, (sx,sy,sz))]; metaballs fuse into one organic form,
    then voxel remesh + Laplacian smooth (the headless-safe sculpt ops of the blender-sculpting skill)."""
    mb = bpy.data.metaballs.new(name)
    mb.resolution = res; mb.render_resolution = res
    mb.threshold = 0.25  # surface close to the element radius, neighbours still fuse
    for t, co, r, s in elements:
        e = mb.elements.new(type=t)
        e.co = co; e.radius = r
        if t in ("ELLIPSOID", "CAPSULE"):
            e.size_x, e.size_y, e.size_z = s
        if t == "CAPSULE":  # metaball capsules lie along local X: stand them up along Z
            e.rotation = (0.7071068, 0.0, 0.7071068, 0.0)
    mo = bpy.data.objects.new(name + "_mb", mb)
    bpy.context.scene.collection.objects.link(mo)
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    me = bpy.data.meshes.new_from_object(mo.evaluated_get(dg))
    bpy.data.objects.remove(mo)
    o = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(o)
    if voxel:
        rm = o.modifiers.new("remesh", "REMESH"); rm.mode = "VOXEL"; rm.voxel_size = voxel
    if smooth:
        sm = o.modifiers.new("smooth", "LAPLACIANSMOOTH"); sm.iterations = smooth; sm.lambda_factor = 0.8
    return _finish(o, m, parent)


def shell(name, src_elements, m, parent, grow, zmin, zmax, voxel=0.012, ymin=-3.0):
    """clothing shell: the same blob grown outward, cut to a height band (bisect by boolean box)"""
    els = [(t, co, r + grow, tuple(v + grow for v in s)) for t, co, r, s in src_elements]
    o = blob(name, els, m, None, voxel=voxel, smooth=4)
    bpy.ops.mesh.primitive_cube_add(size=1, location=(0, (ymin + 3) / 2, (zmin + zmax) / 2))
    box = bpy.context.active_object
    box.scale = (3, 3 - ymin, zmax - zmin)
    b = o.modifiers.new("cut", "BOOLEAN"); b.operation = "INTERSECT"; b.object = box; b.solver = "EXACT"
    box.hide_render = True
    attach(o, parent)
    return o


def pawn2(root):
    """RimWorld-like: no legs; a floating body (torso fused with hips), big head, floating hands"""
    sk = mat("skin", SKIN)
    P = {}
    P["body"] = body = pivot("body", (0, 0, 0.35), root)
    torso_el = [("ELLIPSOID", (0, 0, 0.55), 0.22, (0.85, 0.65, 1.15)),
                ("ELLIPSOID", (0, 0, 0.36), 0.2, (0.95, 0.7, 0.8)),
                ("BALL", (0.13, 0, 0.7), 0.1, (1, 1, 1)), ("BALL", (-0.13, 0, 0.7), 0.1, (1, 1, 1))]
    blob("torso", torso_el, sk, body)
    P["neck"] = neck = pivot("neck", (0, 0, 0.8), body)
    head_el = [("ELLIPSOID", (0, 0, 1.02), 0.25, (1.0, 0.92, 1.0)), ("ELLIPSOID", (0, -0.04, 0.92), 0.16, (0.9, 0.9, 0.7)),
               ("BALL", (0, -0.22, 0.98), 0.04, (1, 1, 1))]
    blob("head", head_el, sk, neck)
    hair_el = [("ELLIPSOID", (0, 0.03, 1.04), 0.25, (1.0, 0.95, 1.0))]
    shell("hair", hair_el, mat("hair", HAIR), neck, 0.015, 0.84, 1.5, ymin=-0.05)
    shell("fringe", hair_el, mat("hair", HAIR), neck, 0.015, 1.13, 1.5)
    ell("bun", (0, 0.22, 1.16), (0.09, 0.08, 0.09), mat("hair", HAIR), neck)
    for x in (0.07, -0.07):
        ell("eye", (x * 1.25, -0.215, 1.0), (0.03, 0.015, 0.04), mat("eye", EYE), neck)
    for side, x in (("l", 0.27), ("r", -0.27)):
        h = pivot("hand_" + side, (x, -0.02, 0.45), body)
        ell("hand", (x, -0.02, 0.45), (0.055, 0.055, 0.055), sk, h)
        P["hand_" + side] = h
    # clothes: chiton = grown torso shell from shoulders down, hem trim and belt
    li = mat("linen", LINEN)
    shell("chiton", torso_el, li, body, 0.025, 0.12, 0.74)
    shell("belt", torso_el, mat("belt", BELT), body, 0.035, 0.43, 0.47)
    shell("hem", torso_el, mat("trim", TRIM), body, 0.035, 0.1, 0.27)
    # weapon in the right hand
    hr = P["hand_r"]
    cyl("spear_shaft", (-0.27, -0.02, 0.1), (-0.27, -0.02, 1.55), 0.016, 0.016, mat("wood", WOOD), hr)
    cyl("spear_head", (-0.27, -0.02, 1.55), (-0.27, -0.02, 1.72), 0.035, 0.0, mat("bronze", BRONZE), hr)
    return P


def walk_pawn2(P, t):
    """procedural: body bobs and leans, hands swing on arcs, head counter-nods"""
    w = t * 2 * math.pi
    P["body"].location.z = 0.35 + 0.025 * abs(math.sin(w))
    P["body"].rotation_euler = Euler((math.radians(-4), math.radians(3 * math.sin(w)), 0))
    P["neck"].rotation_euler = Euler((math.radians(3 * math.sin(2 * w)), 0, 0))
    P["hand_l"].location = (0.27 - 0.08 + 0.0, -0.02 - 0.08 * math.sin(w), 0.45 - 0.35 + 0.02 * math.cos(w))
    P["hand_r"].location = (-0.27 + 0.08, -0.02 + 0.03 * math.sin(w), 0.45 - 0.35)


def quadruped2(root, s):
    """one fused body (torso+neck+head) from metaballs, legs as tapered limbs"""
    coat = mat(s["name"] + "_coat", s["coat"])
    P = {}
    L, H, leg = s["len"], s["h"], s["leg"]
    z = leg + H * 0.45
    P["body"] = body = pivot("body", (0, 0, z), root)
    hd = (0, -L * 0.5 - s["neck"] * 0.5, z + s["neck"] * 0.75)
    els = [("ELLIPSOID", (0, 0, z), H * 0.5, (s["w"] / (H * 0.5), L * 0.5 / (H * 0.5) * 0.75, 1.0)),
           ("ELLIPSOID", (0, -L * 0.3, z + H * 0.05), H * 0.5, (s["w"] / (H * 0.5) * 1.05, 0.7, 1.02)),
           ("ELLIPSOID", (0, L * 0.3, z), H * 0.48, (s["w"] / (H * 0.5), 0.7, 1.0)),
           ("CAPSULE", (0, -L * 0.48, z + s["neck"] * 0.4), H * 0.27, (s["neck"] * 0.45, 1, 1))]
    blob("torso", els, coat, body, voxel=0.015 * L, smooth=8)
    P["neck"] = neck = pivot("neck", (0, -L * 0.42, z + H * 0.1), body)
    he = [("ELLIPSOID", hd, s["head"] * 0.7, (0.8, 1.0, 0.85)),
          ("ELLIPSOID", (0, hd[1] - s["head"] * 0.7, hd[2] - s["head"] * 0.3), s["head"] * 0.5, (0.8, 1.0, 0.8))]
    blob("head", he, coat, neck, voxel=0.01, smooth=5)
    ell("muzzle", (0, hd[1] - s["head"] * 0.95, hd[2] - s["head"] * 0.38), (s["head"] * 0.38, s["head"] * 0.25, s["head"] * 0.32),
        mat(s["name"] + "_muzzle", s.get("muzzle", s["coat"])), neck)
    hv = Vector(hd)
    for x in (1, -1):
        ell("eye", tuple(hv + Vector((x * s["head"] * 0.5, -s["head"] * 0.35, s["head"] * 0.18))), (0.018, 0.015, 0.022), mat("eye", EYE), neck)
        ell("ear", tuple(hv + Vector((x * s["head"] * 0.7, s["head"] * 0.15, s["head"] * 0.35))), (s["head"] * 0.38, 0.03, 0.07), coat, neck,
            rot=(0, x * s.get("ear_tilt", 20), 0))
        if s.get("horns") == "goat":
            b = hv + Vector((x * 0.045, 0.0, s["head"] * 0.55))
            tube("horn", [tuple(b), tuple(b + Vector((x * 0.03, 0.08, 0.1))), tuple(b + Vector((x * 0.05, 0.2, 0.08))), tuple(b + Vector((x * 0.06, 0.24, 0.0)))],
                 0.028, mat("horn", (200, 180, 140)), neck, taper=[1, 0.8, 0.5, 0.2])
        if s.get("horns") == "cow":
            b = hv + Vector((x * s["head"] * 0.5, 0.02, s["head"] * 0.5))
            tube("horn", [tuple(b), tuple(b + Vector((x * 0.14, 0.0, 0.02))), tuple(b + Vector((x * 0.22, -0.04, 0.14)))],
                 0.038, mat("horn", (225, 210, 170)), neck, taper=[1, 0.7, 0.25])
    for i, (x, y) in enumerate(((s["w"] * 0.55, -L * 0.33), (-s["w"] * 0.55, -L * 0.33), (s["w"] * 0.55, L * 0.33), (-s["w"] * 0.55, L * 0.33))):
        hip = pivot(f"hip{i}", (x, y, leg + H * 0.15), root)
        blob(f"leg{i}", [("CAPSULE", (x, y, leg * 0.75), s["leg_r"] * 1.5, (leg * 0.25, 1, 1)),
                         ("CAPSULE", (x, y, leg * 0.3), s["leg_r"] * 0.9, (leg * 0.28, 1, 1))], coat, hip, voxel=0.01, smooth=4)
        P["blob_rot"] = True
        cyl(f"hoof{i}", (x, y, 0.07), (x, y, 0.0), s["leg_r"] * 0.85, s["leg_r"] * 0.9, mat("hoof", (50, 38, 34)), hip)
        P[f"hip{i}"] = hip
    tb = Vector((0, L * 0.5, z + H * 0.2))
    tube("tail", [tuple(tb), tuple(tb + Vector((0, 0.06, -0.05))), tuple(tb + Vector((0, 0.08, -s["tail"])))], 0.025, coat, body,
         taper=[1, 0.8, 1.6 if s["name"] == "cow" else 0.6])
    if s.get("spots"):
        sp = mat(s["name"] + "_spot", s["spots"])
        shell("spots", [("ELLIPSOID", (0, 0, z), H * 0.5, (s["w"] / (H * 0.5), L * 0.5 / (H * 0.5) * 0.75, 1.0))], sp, body, 0.01, z - H * 0.1, z + H)
    return P


if __name__ == "__main__":
    main2() if os.environ.get("LR_V2") else main()
