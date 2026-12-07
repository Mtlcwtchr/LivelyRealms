"""LR-246 probe v3: RimWorld-like legless pawn and legless animals, detailed sculpt from code,
64 px/m, G-buffer + AO + shadow for pixelize3.py.

  python scene3.py out_dir      (bpy 5.3 from pip; headless Cycles CPU)

Sculpt = metaballs fused -> voxel remesh -> Laplacian smooth -> displacement by procedural textures
(folds: banded wood texture, fur: clouds), as in the blender-sculpting skill (headless-safe ops only).
Patterns (hem bands, coat patches, horn rings) are procedural material colours in object space,
so they stick to the model while it moves.
"""
import math
import os
import sys

import bpy
from mathutils import Euler, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scene as S  # noqa: E402
from scene import attach, blob, cyl, ell, pivot, shell, tube  # noqa: E402

OUT = sys.argv[-1]
PPM = 64  # pixels per metre
SHADOW = (255, 0, 255)


def lin(rgb):
    return [((c / 255 + 0.055) / 1.055) ** 2.4 if c > 10 else c / 255 / 12.92 for c in rgb]


def nodemat(name, build):
    if name in S.MATS:
        return S.MATS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    e = nt.nodes.new("ShaderNodeEmission"); o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(e.outputs[0], o.inputs[0])
    build(nt, e)
    S.MATS[name] = m
    return m


def flat(name, rgb):
    return nodemat(name, lambda nt, e: e.inputs["Color"].__setattr__("default_value", (*lin(rgb), 1)))


def ramp_node(nt, stops):
    cr = nt.nodes.new("ShaderNodeValToRGB")
    cr.color_ramp.interpolation = "CONSTANT"
    els = cr.color_ramp.elements
    while len(els) < len(stops):
        els.new(0.5)
    for el, (pos, rgb) in zip(els, stops):
        el.position = pos; el.color = (*lin(rgb), 1)
    return cr


def bands(name, axis_stops, axis=2):
    """colour by object-space coordinate (hem/belt bands, horn rings): stops [(value, rgb)] in metres"""
    def b(nt, e):
        tc = nt.nodes.new("ShaderNodeTexCoord"); sep = nt.nodes.new("ShaderNodeSeparateXYZ")
        nt.links.new(tc.outputs["Object"], sep.inputs[0])
        lo = axis_stops[0][0]; hi = axis_stops[-1][0] + 1e-3
        mr = nt.nodes.new("ShaderNodeMapRange"); mr.inputs["From Min"].default_value = lo; mr.inputs["From Max"].default_value = hi
        nt.links.new(sep.outputs[axis], mr.inputs["Value"])
        cr = ramp_node(nt, [((v - lo) / (hi - lo), c) for v, c in axis_stops])
        nt.links.new(mr.outputs[0], cr.inputs[0]); nt.links.new(cr.outputs[0], e.inputs["Color"])
    return nodemat(name, b)


def patches(name, base, spot, scale=3.0, cut=0.62, seed=0.0):
    """coat patches: noise in object space, hard threshold"""
    def b(nt, e):
        tc = nt.nodes.new("ShaderNodeTexCoord"); nz = nt.nodes.new("ShaderNodeTexNoise")
        nz.noise_dimensions = "4D"
        nz.inputs["Scale"].default_value = scale; nz.inputs["Detail"].default_value = 2
        nz.inputs["W"].default_value = seed
        nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
        cr = ramp_node(nt, [(0.0, base), (cut, spot)])
        nt.links.new(nz.outputs["Fac"], cr.inputs[0]); nt.links.new(cr.outputs[0], e.inputs["Color"])
    return nodemat(name, b)


def displace(o, kind, size, strength, **kw):
    tex = bpy.data.textures.new(o.name + "_" + kind, kind)
    tex.noise_scale = size
    for k, v in kw.items():
        setattr(tex, k, v)
    d = o.modifiers.new("disp", "DISPLACE")
    d.texture = tex; d.strength = strength; d.texture_coords = "LOCAL"
    return d


def shadow_disc(root, rx, ry):
    bpy.ops.mesh.primitive_circle_add(vertices=32, radius=1, fill_type="NGON", location=(0, 0, 0.002))
    o = bpy.context.active_object
    o.scale = (rx, ry, 1)
    o.data.materials.append(flat("shadow", SHADOW))
    attach(o, root)
    return o


# ------------------------------------------------------------------ palette
SKIN = (226, 168, 128)
HAIR = (62, 38, 30)
LINEN = (232, 222, 196)
MADDER = (170, 50, 38)
LEATHER = (112, 70, 42)
BRONZE = (205, 150, 70)
ASH = (150, 108, 66)
WHITE = (246, 242, 232)
IRIS = (70, 52, 40)
LIPS = (176, 96, 84)


def eye(name, x, y, z, s, parent, iris=IRIS, horizontal=False):
    ell(name + "_white", (x, y, z), (0.045 * s, 0.018 * s, 0.05 * s), flat("sclera", WHITE), parent)
    iw = (0.032, 0.014) if horizontal else (0.026, 0.034)
    ell(name + "_iris", (x, y - 0.012 * s, z - 0.004 * s), (iw[0] * s, 0.012 * s, iw[1] * s), flat("iris_" + str(iris), iris), parent)
    ell(name + "_glint", (x - 0.012 * s, y - 0.022 * s, z + 0.014 * s), (0.008 * s, 0.006 * s, 0.008 * s), flat("glint", (255, 255, 255)), parent)


def pawn3(root):
    sk = flat("skin", SKIN)
    hair = flat("hair", HAIR)
    P = {}
    shadow_disc(root, 0.26, 0.2)
    P["body"] = body = pivot("body", (0, 0, 0.3), root)
    torso_el = [("ELLIPSOID", (0, 0, 0.8), 0.2, (1.15, 0.72, 0.95)),
                ("BALL", (0.17, 0, 0.88), 0.09, (1, 1, 1)), ("BALL", (-0.17, 0, 0.88), 0.09, (1, 1, 1)),
                ("ELLIPSOID", (0, 0, 0.6), 0.16, (1.0, 0.75, 1.0)),
                ("ELLIPSOID", (0, 0.01, 0.44), 0.19, (1.05, 0.8, 0.85))]
    blob("torso", torso_el, sk, body, voxel=0.008, smooth=6)
    cyl("neck", (0, 0, 0.9), (0, 0, 1.0), 0.06, 0.055, sk, body)
    P["head"] = head = pivot("head", (0, 0, 0.98), body)
    head_el = [("ELLIPSOID", (0, 0.02, 1.18), 0.26, (1.0, 0.95, 1.0)),
               ("ELLIPSOID", (0, -0.05, 1.06), 0.19, (0.98, 0.85, 0.78)),
               ("BALL", (0, -0.15, 0.99), 0.07, (1, 1, 1)),
               ("ELLIPSOID", (0.26, 0.01, 1.12), 0.05, (0.5, 0.9, 1.2)), ("ELLIPSOID", (-0.26, 0.01, 1.12), 0.05, (0.5, 0.9, 1.2))]
    blob("head", head_el, sk, head, voxel=0.007, smooth=5)
    ell("nose", (0, -0.255, 1.1), (0.028, 0.03, 0.04), sk, head)
    for x in (0.09, -0.09):
        eye("eye", x, -0.228, 1.15, 1.0, head)
        ell("brow", (x, -0.235, 1.215), (0.045, 0.012, 0.012), hair, head, rot=(0, -8 if x > 0 else 8, 0))
    ell("mouth", (0, -0.235, 1.035), (0.035, 0.01, 0.01), flat("lips", LIPS), head)
    # hair: cap shell + locks
    cap = [("ELLIPSOID", (0, 0.03, 1.19), 0.26, (1.0, 0.96, 1.0))]
    h1 = shell("hair_cap", cap, hair, head, 0.022, 1.0, 1.6, voxel=0.007, ymin=-0.13)
    displace(h1, "WOOD", 0.02, 0.012, wood_type="BANDNOISE", noise_basis_2="SIN", turbulence=4)
    shell("hair_front", cap, hair, head, 0.022, 1.2, 1.6, voxel=0.007)
    for i in range(6):  # locks falling over the forehead and temples
        a = math.radians(-55 + i * 22)
        x0, y0 = math.sin(a) * 0.12, -math.cos(a) * 0.12
        tube(f"lock{i}", [(x0, y0, 1.44), (x0 * 1.9, y0 * 1.9 - 0.02, 1.37), (x0 * 2.2, y0 * 2.1 - 0.03, 1.25)], 0.032, hair, head, taper=[1.0, 1.1, 0.4])
    ell("bun", (0, 0.24, 1.3), (0.1, 0.09, 0.1), hair, head)
    # hands: mittens with a thumb, floating
    for side, x in (("l", 0.3), ("r", -0.3)):
        h = pivot("hand_" + side, (x, -0.02, 0.55), body)
        blob("hand", [("ELLIPSOID", (x, -0.02, 0.55), 0.07, (0.85, 0.7, 1.1)),
                      ("BALL", (x - math.copysign(0.04, x), -0.06, 0.58), 0.035, (1, 1, 1))], sk, h, voxel=0.006, smooth=3)
        P["hand_" + side] = h
    # chiton: shell with vertical folds, overfold at the chest, belt, pins, patterned hem
    chiton_m = bands("chiton", [(0.2, MADDER), (0.3, LINEN), (0.33, MADDER), (0.35, LINEN), (0.95, LINEN)])
    c = shell("chiton", torso_el, chiton_m, body, 0.03, 0.24, 0.93, voxel=0.008)
    displace(c, "WOOD", 0.03, 0.04, wood_type="BANDNOISE", noise_basis_2="SIN", turbulence=2)
    over = shell("overfold", torso_el, bands("overfold", [(0.62, MADDER), (0.64, LINEN), (0.9, LINEN)]), body, 0.045, 0.62, 0.86, voxel=0.008)
    displace(over, "WOOD", 0.03, 0.018, wood_type="BANDNOISE", noise_basis_2="SIN", turbulence=3)
    shell("belt", torso_el, flat("belt", LEATHER), body, 0.05, 0.585, 0.615, voxel=0.006)
    ell("knot", (0.06, -0.15, 0.595), (0.03, 0.02, 0.025), flat("belt", LEATHER), body)
    for x in (0.15, -0.15):
        ell("pin", (x, -0.07, 0.96), (0.022, 0.018, 0.022), flat("bronze", BRONZE), body)
    # spear: ash shaft, leather wrap, socket, leaf blade
    hr = P["hand_r"]
    X = -0.32
    X = -0.3
    cyl("shaft", (X, -0.03, 0.0), (X, -0.03, 1.8), 0.016, 0.014, flat("ash", ASH), hr)
    cyl("wrap", (X, -0.03, 0.5), (X, -0.03, 0.62), 0.02, 0.02, bands("wrap", [(0.5, LEATHER), (0.52, (80, 50, 30)), (0.54, LEATHER), (0.56, (80, 50, 30)), (0.58, LEATHER), (0.62, LEATHER)]), hr)
    cyl("socket", (X, -0.03, 1.78), (X, -0.03, 1.86), 0.022, 0.016, flat("bronze", BRONZE), hr)
    ell("blade", (X, -0.03, 1.98), (0.045, 0.01, 0.13), flat("bronze", BRONZE), hr)
    cyl("butt", (X, -0.03, 0.0), (X, -0.03, -0.04), 0.017, 0.006, flat("bronze", BRONZE), hr)
    return P


def walk_pawn3(P, t):
    w = t * 2 * math.pi
    P["body"].location.z = 0.3 + 0.03 * abs(math.sin(w))
    P["body"].rotation_euler = Euler((math.radians(-5), math.radians(4 * math.sin(w)), math.radians(3 * math.sin(w))))
    P["head"].rotation_euler = Euler((math.radians(3 * math.sin(2 * w + 0.6)), math.radians(-2 * math.sin(w)), 0))
    P["hand_l"].location = Vector((0.28, -0.02 - 0.12 * math.sin(w), 0.25 + 0.03 * math.cos(2 * w)))
    P["hand_r"].location = Vector((-0.3, -0.02 + 0.04 * math.sin(w), 0.25 + 0.02 * math.cos(2 * w)))


# ------------------------------------------------------------------ legless animals
def goat3(root):
    coat = patches("goat_coat", (120, 74, 44), (236, 226, 204), scale=2.6, cut=0.56, seed=1.3)
    light = flat("goat_light", (236, 226, 204))
    P = {}
    shadow_disc(root, 0.22, 0.42)
    P["body"] = body = pivot("body", (0, 0, 0.3), root)
    els = [("ELLIPSOID", (0, 0.02, 0.6), 0.22, (0.85, 1.25, 0.95)),
           ("ELLIPSOID", (0, -0.17, 0.64), 0.21, (0.9, 0.8, 1.05)),
           ("ELLIPSOID", (0, 0.2, 0.62), 0.2, (0.9, 0.8, 0.95)),
           ("ELLIPSOID", (0, -0.03, 0.48), 0.17, (0.8, 1.2, 0.7)),
           ("CAPSULE", (0, -0.3, 0.76), 0.12, (0.09, 1, 1))]
    b = blob("body", els, coat, body, voxel=0.01, smooth=6)
    displace(b, "CLOUDS", 0.03, 0.012)
    tube("tail", [(0, 0.4, 0.68), (0, 0.45, 0.76), (0, 0.44, 0.82)], 0.035, light, body, taper=[1, 0.9, 0.4])
    P["head"] = head = pivot("head", (0, -0.34, 0.82), body)
    he = [("ELLIPSOID", (0, -0.42, 0.92), 0.11, (0.85, 1.0, 0.95)),
          ("ELLIPSOID", (0, -0.55, 0.86), 0.075, (0.8, 1.1, 0.85))]
    h = blob("head", he, coat, head, voxel=0.006, smooth=4)
    displace(h, "CLOUDS", 0.02, 0.005)
    ell("nose", (0, -0.63, 0.86), (0.035, 0.02, 0.028), flat("goat_nose", (70, 50, 46)), head)
    tube("beard", [(0, -0.56, 0.8), (0, -0.57, 0.74), (0, -0.55, 0.69)], 0.028, light, head, taper=[1, 0.8, 0.2])
    for x in (1, -1):
        eye("geye", x * 0.075, -0.49, 0.95, 0.75, head, iris=(196, 150, 60), horizontal=True)
        tube("ear", [(x * 0.08, -0.4, 0.97), (x * 0.17, -0.42, 0.93), (x * 0.2, -0.45, 0.86)], 0.028, coat, head, taper=[0.8, 1.2, 0.5])
        horn = bands("horn", [(0.98, (170, 150, 120)), (1.0, (214, 196, 160)), (1.02, (170, 150, 120)), (1.04, (214, 196, 160)), (1.06, (170, 150, 120)),
                              (1.08, (214, 196, 160)), (1.1, (190, 172, 140)), (1.2, (190, 172, 140))])
        tube("horn", [(x * 0.04, -0.42, 1.0), (x * 0.06, -0.38, 1.08), (x * 0.08, -0.3, 1.12), (x * 0.1, -0.22, 1.08), (x * 0.11, -0.19, 1.02)],
             0.03, horn, head, taper=[1, 0.85, 0.65, 0.4, 0.15])
    head.scale = (1.35, 1.35, 1.35)
    head.location.y += 0.1
    return P


def cow3(root):
    coat = patches("cow_coat", (150, 70, 38), (120, 54, 30), scale=1.8, cut=0.6, seed=4.1)
    muzzle = flat("cow_muzzle", (226, 196, 170))
    P = {}
    shadow_disc(root, 0.42, 0.8)
    P["body"] = body = pivot("body", (0, 0, 0.32), root)
    els = [("ELLIPSOID", (0, 0.05, 0.95), 0.4, (0.85, 1.45, 0.92)),
           ("ELLIPSOID", (0, -0.25, 1.22), 0.25, (0.8, 1.2, 0.6)),
           ("ELLIPSOID", (0, 0.1, 0.72), 0.3, (0.75, 1.3, 0.6)),
           ("ELLIPSOID", (0, -0.45, 1.0), 0.38, (0.9, 0.8, 1.0)),
           ("ELLIPSOID", (0, 0.55, 0.98), 0.37, (0.9, 0.8, 0.95)),
           ("ELLIPSOID", (0, -0.4, 1.28), 0.18, (0.9, 0.9, 0.6)),
           ("ELLIPSOID", (0, -0.62, 0.78), 0.16, (0.8, 0.6, 1.1))]
    b = blob("body", els, coat, body, voxel=0.014, smooth=6)
    displace(b, "CLOUDS", 0.04, 0.016)
    tube("tail", [(0, 0.9, 1.15), (0, 0.98, 0.95), (0, 0.98, 0.65)], 0.03, coat, body, taper=[1, 0.7, 0.7])
    ell("tuft", (0, 0.98, 0.6), (0.05, 0.05, 0.09), flat("tuft", (70, 40, 26)), body)
    P["head"] = head = pivot("head", (0, -0.7, 1.12), body)
    he = [("ELLIPSOID", (0, -0.82, 1.18), 0.19, (0.9, 0.95, 0.95)),
          ("ELLIPSOID", (0, -1.0, 1.06), 0.15, (0.85, 0.9, 0.85))]
    h = blob("head", he, coat, head, voxel=0.008, smooth=4)
    displace(h, "CLOUDS", 0.03, 0.006)
    ell("muzzle", (0, -1.11, 1.02), (0.13, 0.07, 0.1), muzzle, head)
    for x in (1, -1):
        ell("nostril", (x * 0.045, -1.175, 1.03), (0.022, 0.01, 0.018), flat("nostril", (80, 50, 44)), head)
        eye("ceye", x * 0.13, -0.92, 1.22, 1.0, head, iris=(40, 28, 24))
        tube("ear", [(x * 0.15, -0.8, 1.27), (x * 0.27, -0.82, 1.25), (x * 0.32, -0.86, 1.2)], 0.04, coat, head, taper=[0.8, 1.2, 0.5])
        horn = bands("chorn", [(1.3, (220, 206, 170)), (1.42, (236, 226, 196)), (1.5, (110, 96, 80)), (1.6, (60, 52, 46))])
        tube("horn", [(x * 0.1, -0.8, 1.33), (x * 0.22, -0.8, 1.36), (x * 0.3, -0.84, 1.45), (x * 0.3, -0.88, 1.55)], 0.04, horn, head,
             taper=[1, 0.8, 0.5, 0.15])
    head.scale = (1.35, 1.35, 1.35)
    head.location.y += 0.18
    head.location.z -= 0.05
    return P


def float_anim(P, t, bob=0.03, base=0.3):
    w = t * 2 * math.pi
    P["body"].location.z = base + bob * (0.5 + 0.5 * math.sin(w))
    P["body"].rotation_euler = Euler((math.radians(3 * math.sin(w + 1.0)), math.radians(2 * math.sin(w)), 0))
    P["head"].rotation_euler = Euler((math.radians(-6 * math.sin(w + 0.8)), 0, math.radians(4 * math.sin(w * 0.5 * 2))))


# ------------------------------------------------------------------ passes
def ao_override():
    m = bpy.data.materials.get("ovr_ao")
    if m:
        return m
    m = bpy.data.materials.new("ovr_ao"); m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    ao = nt.nodes.new("ShaderNodeAmbientOcclusion"); ao.samples = 16; ao.inputs["Distance"].default_value = 0.12
    e = nt.nodes.new("ShaderNodeEmission"); o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(ao.outputs["AO"], e.inputs["Color"]); nt.links.new(e.outputs[0], o.inputs[0])
    return m


def render_passes(path):
    sc = bpy.context.scene
    vl = sc.view_layers[0]
    for kind in ("albedo", "normal", "depth", "ao"):
        vl.material_override = {"albedo": None, "normal": S.override("normal"), "depth": S.override("depth"), "ao": ao_override()}[kind]
        sc.cycles.samples = 16 if kind == "ao" else 1
        sc.render.filepath = f"{path}_{kind}.png"
        bpy.ops.render.render(write_still=True)
    vl.material_override = None


def bake_modifiers():
    """apply every modifier once (remesh, smooth, boolean, displace): frames then only re-pose"""
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    for o in list(bpy.context.scene.objects):
        if o.type == "MESH" and o.modifiers:
            me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
            o.modifiers.clear()
            o.data = me
    for o in list(bpy.context.scene.objects):
        if o.type == "MESH" and o.hide_render:
            bpy.data.objects.remove(o)


def shoot(name, build, anim, frames, size_m, target_z, out):
    S.reset(); S.MATS.clear()
    root = pivot("root", (0, 0, 0))
    P = build(root)
    bake_modifiers()
    S.camera(int(size_m * PPM), size_m, target_z)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out, name + ".blend"))  # for manual polish (blender-mcp)
    for d, yaw in S.DIRS.items():
        root.rotation_euler = Euler((0, 0, math.radians(yaw)))
        for f in range(frames):
            anim(P, f / frames)
            render_passes(os.path.join(out, f"{name}_{d}_{f}"))


def main():
    os.makedirs(OUT, exist_ok=True)
    only = os.environ.get("LR_ONLY", "")
    jobs = [("pawn3", pawn3, walk_pawn3, 4, 2.0, 0.9),
            ("goat3", goat3, lambda P, t: float_anim(P, t, 0.03, 0.3), 4, 1.75, 0.65),
            ("cow3", cow3, lambda P, t: float_anim(P, t, 0.04, 0.32), 4, 2.75, 0.95)]
    for j in jobs:
        if not only or j[0] in only.split(","):
            shoot(*j, OUT)


if __name__ == "__main__":
    main()
