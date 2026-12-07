"""LR-246 probe v4: anatomical base meshes from open CC0 data (Quaternius animated animals, CC0),
restyled procedurally: legs replaced by the body flowing down to the ground (RimWorld-like), our palette per material,
the pack's own skeletal Walk animation for body/head/tail motion, then the same G-buffer -> pixel pass.

  python scene4.py <models_dir> out_dir
"""
import math
import os
import sys

import bpy
from mathutils import Euler, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import scene as S  # noqa: E402
import scene3 as S3  # noqa: E402

MODELS, OUT = sys.argv[-2], sys.argv[-1]

SPECIES = {
    "cow": {"file": "Cow.gltf", "length": 2.3, "cut": 0.47, "frame_m": 3.0, "target_z": 0.55,
            "colors": {"Main": (150, 72, 40), "Main_Light": (232, 214, 190), "Muzzle": (214, 160, 140), "Horns": (226, 212, 176),
                       "Hooves": (60, 44, 36), "Eye_Black": (24, 18, 20), "Eye_White": (246, 242, 232)}},
    "deer": {"file": "Deer.gltf", "length": 1.8, "cut": 0.52, "frame_m": 2.5, "target_z": 0.55,
             "colors": {"Main": (150, 96, 56), "Main_Dark": (96, 60, 36), "Main_Light": (232, 214, 186), "Hooves": (50, 38, 32),
                        "Eye_Black": (24, 18, 20), "Eye_Lighter": (90, 70, 60), "Eye_White": (246, 242, 232)}},
    "horse": {"file": "Horse.gltf", "length": 2.3, "cut": 0.5, "frame_m": 3.0, "target_z": 0.7, "colors": {}},
    "bull": {"file": "Bull.gltf", "length": 2.4, "cut": 0.45, "frame_m": 3.0, "target_z": 0.6, "colors": {}},
    "stag": {"file": "Stag.gltf", "length": 1.9, "cut": 0.42, "frame_m": 2.6, "target_z": 0.7, "colors": {}},
    "donkey": {"file": "Donkey.gltf", "length": 1.8, "cut": 0.48, "frame_m": 2.5, "target_z": 0.6, "colors": {}},
    "alpaca": {"file": "Alpaca.gltf", "length": 1.6, "cut": 0.4, "frame_m": 2.4, "target_z": 0.7, "colors": {}},
    "wolf": {"file": "Wolf.gltf", "length": 1.4, "cut": 0.45, "frame_m": 2.0, "target_z": 0.4, "colors": {}},
    "fox": {"file": "Fox.gltf", "length": 1.0, "cut": 0.45, "frame_m": 1.6, "target_z": 0.3, "colors": {}},
    "dog": {"file": "Husky.gltf", "length": 1.2, "cut": 0.45, "frame_m": 1.8, "target_z": 0.35, "colors": {}},
}


def build(sp):
    bpy.ops.import_scene.gltf(filepath=os.path.join(MODELS, sp["file"]))
    obs = list(bpy.context.scene.objects)
    arm = next(o for o in obs if o.type == "ARMATURE")
    meshes = [o for o in obs if o.type == "MESH"]
    root = S.pivot("root", (0, 0, 0))
    top = [o for o in obs if o.parent is None]
    holder = S.pivot("holder", (0, 0, 0), root)
    for o in top:
        o.parent = holder
    bpy.context.view_layer.update()
    pts = [o.matrix_world @ Vector(c) for o in meshes for c in o.bound_box]
    mn = Vector([min(p[i] for p in pts) for i in range(3)]); mx = Vector([max(p[i] for p in pts) for i in range(3)])
    k = sp["length"] / (mx.y - mn.y)
    holder.scale = (k, k, k)
    holder.location = (-(mn.x + mx.x) / 2 * k, -(mn.y + mx.y) / 2 * k, -mn.z * k)
    height = (mx.z - mn.z) * k
    # our palette: flat emission per material name (fallback: the pack's base colour)
    for m in bpy.data.materials:
        rgb = sp["colors"].get(m.name)
        if rgb is None and m.use_nodes and "Principled BSDF" in m.node_tree.nodes:
            c = m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value
            rgb = tuple(int(255 * (v ** (1 / 2.2))) for v in c[:3])
        if rgb is None:
            continue
        nt = m.node_tree
        for n in list(nt.nodes):
            nt.nodes.remove(n)
        e = nt.nodes.new("ShaderNodeEmission"); o = nt.nodes.new("ShaderNodeOutputMaterial")
        e.inputs["Color"].default_value = (*S3.lin(rgb), 1)
        nt.links.new(e.outputs[0], o.inputs[0])
    # RimWorld-like: the legs go, the body itself flows down to the ground (skirt built per frame in skirt())
    root["cut_z"] = height * sp["cut"]
    S3.shadow_disc(root, sp["length"] * 0.2, sp["length"] * 0.42)
    act = bpy.data.actions.get("Walk")
    arm.animation_data_create()
    arm.animation_data.action = act
    # Blender 5 slotted actions: bind the first slot if needed
    if hasattr(arm.animation_data, "action_slot") and act.slots:
        arm.animation_data.action_slot = act.slots[0]
    return root, act, meshes


def _hull(pts):
    pts = sorted(set(pts))
    if len(pts) < 3:
        return pts
    def cross(o, a, b):
        return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    lo, hi = [], []
    for p in pts:
        while len(lo) >= 2 and cross(lo[-2], lo[-1], p) <= 0:
            lo.pop()
        lo.append(p)
    for p in reversed(pts):
        while len(hi) >= 2 and cross(hi[-2], hi[-1], p) <= 0:
            hi.pop()
        hi.append(p)
    return lo[:-1] + hi[:-1]


def _resample(poly, n):
    seg = [(poly[i], poly[(i + 1) % len(poly)]) for i in range(len(poly))]
    lens = [math.dist(a, b) for a, b in seg]
    tot = sum(lens); out = []
    for k in range(n):
        d = tot * k / n
        for (a, b), L in zip(seg, lens):
            if d <= L:
                t = d / L if L else 0
                out.append((a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t))
                break
            d -= L
    return out


def skirt(root, meshes, cut_z, ground=0.04, n=64, loft=False):
    """Bake the posed meshes, cut everything below cut_z (legs), and loft one widened 'lower body' from the
    convex hull of the cut sections (leg stumps + belly) down to the ground: RimWorld-like, no legs, no floating."""
    import bmesh
    dg = bpy.context.evaluated_depsgraph_get()
    out, pts, main_mat = [], [], None
    for o in meshes:
        ev = o.evaluated_get(dg)
        me = bpy.data.meshes.new_from_object(ev, depsgraph=dg)
        me.transform(o.matrix_world)
        bm = bmesh.new(); bm.from_mesh(me)
        geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
        bmesh.ops.bisect_plane(bm, geom=geom, plane_co=(0, 0, cut_z), plane_no=(0, 0, 1), clear_inner=True)
        bnd = [e for e in bm.edges if e.is_boundary and all(abs(v.co.z - cut_z) < 1e-4 for v in e.verts)]
        # connected cut sections; drop slivers such as the tail
        seen, comps = set(), []
        for e in bnd:
            if e in seen:
                continue
            stack, comp = [e], []
            while stack:
                x = stack.pop()
                if x in seen:
                    continue
                seen.add(x); comp.append(x)
                for v in x.verts:
                    stack += [y for y in v.link_edges if y in bnd and y not in seen]
            vs = {v for x in comp for v in x.verts}
            xs = [v.co.x for v in vs]; ys = [v.co.y for v in vs]
            comps.append(((max(xs) - min(xs)) * (max(ys) - min(ys)), [(v.co.x, v.co.y) for v in vs]))
        if comps:
            big = max(c[0] for c in comps)
            for area, p in comps:
                if area >= 0.12 * big:
                    pts += p
        bmesh.ops.holes_fill(bm, edges=bnd, sides=0)
        bmesh.ops.translate(bm, verts=bm.verts[:], vec=(0, 0, ground - cut_z))  # body sits right on the ground
        for f in bm.faces:
            f.smooth = True
        bm.to_mesh(me); bm.free()
        if main_mat is None:
            main_mat = next((m for m in me.materials if m and m.name == "Main"), None)
        ob = bpy.data.objects.new(o.name + "_cut", me)
        bpy.context.scene.collection.objects.link(ob)
        out.append(ob)
    if loft and len(pts) >= 3:
        ring = _resample(_hull(pts), n)
        cx = sum(p[0] for p in ring) / n; cy = sum(p[1] for p in ring) / n
        # soften the hull toward a superellipse of the same extent: a rounded lower body, not a box
        ax = max(abs(p[0] - cx) for p in ring); ay = max(abs(p[1] - cy) for p in ring)
        soft = []
        for x, y in ring:
            a = math.atan2((y - cy) / ay, (x - cx) / ax)
            c, s_ = math.cos(a), math.sin(a)
            ex = cx + ax * math.copysign(abs(c) ** 0.7, c); ey = cy + ay * math.copysign(abs(s_) ** 0.7, s_)
            soft.append((x * 0.4 + ex * 0.6, y * 0.4 + ey * 0.6))
        ring = soft
        h = cut_z - ground
        rings = [(cut_z + 0.1, 0.82), (cut_z, 0.96), (cut_z - h * 0.35, 0.93), (cut_z - h * 0.75, 0.82), (ground, 0.72)]
        bm = bmesh.new()
        R = [[bm.verts.new((cx + (x - cx) * s, cy + (y - cy) * s, z)) for x, y in ring] for z, s in rings]
        for a, b in zip(R, R[1:]):
            for i in range(n):
                bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
        bm.faces.new(list(reversed(R[-1])))
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
        for f in bm.faces:
            f.smooth = True
        me = bpy.data.meshes.new("skirt"); bm.to_mesh(me); bm.free()
        if main_mat:
            me.materials.append(main_mat)
        ob = bpy.data.objects.new("skirt", me)
        sub = ob.modifiers.new("sub", "SUBSURF"); sub.levels = sub.render_levels = 1
        bpy.context.scene.collection.objects.link(ob)
        out.append(ob)
    for o in meshes:
        o.hide_render = True
    return out


def shoot(name, sp, frames=4):
    S.reset(); S.MATS.clear()
    root, act, meshes = build(sp)
    size = sp["frame_m"]
    S.camera(int(size * S3.PPM), size, sp["target_z"])
    f0, f1 = act.frame_range
    sc = bpy.context.scene
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, name + ".blend"))
    for f in range(frames):
        root.rotation_euler = Euler((0, 0, 0))
        sc.frame_set(int(round(f0 + (f1 - f0) * f / frames)))
        bpy.context.view_layer.update()
        baked = skirt(root, meshes, root["cut_z"])
        for ob in baked:  # follow the root's yaw
            ob.parent = root
        for d, yaw in S.DIRS.items():
            root.rotation_euler = Euler((0, 0, math.radians(yaw)))  # the pack faces +Y; our front is -Y
            S3.render_passes(os.path.join(OUT, f"{name}_{d}_{f}"))
        if f == 0:
            bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, name + "_skirt.blend"))
        for ob in baked:
            bpy.data.objects.remove(ob)


def main():
    os.makedirs(OUT, exist_ok=True)
    only = os.environ.get("LR_ONLY", "cow,deer")
    for n in only.split(","):
        shoot(n, SPECIES[n])


if __name__ == "__main__":
    main()
