"""LR-246 probe v4: anatomical base meshes from open CC0 data (Quaternius animated animals, CC0),
restyled procedurally: legs cut away (RimWorld-like floating body), our palette per material,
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
    "cow": {"file": "Cow.gltf", "length": 2.3, "cut": 0.47, "frame_m": 3.0, "target_z": 1.0,
            "colors": {"Main": (150, 72, 40), "Main_Light": (232, 214, 190), "Muzzle": (214, 160, 140), "Horns": (226, 212, 176),
                       "Hooves": (60, 44, 36), "Eye_Black": (24, 18, 20), "Eye_White": (246, 242, 232)}},
    "deer": {"file": "Deer.gltf", "length": 1.8, "cut": 0.52, "frame_m": 2.5, "target_z": 1.0,
             "colors": {"Main": (150, 96, 56), "Main_Dark": (96, 60, 36), "Main_Light": (232, 214, 186), "Hooves": (50, 38, 32),
                        "Eye_Black": (24, 18, 20), "Eye_Lighter": (90, 70, 60), "Eye_White": (246, 242, 232)}},
    "horse": {"file": "Horse.gltf", "length": 2.2, "cut": 0.5, "frame_m": 3.0, "target_z": 1.1, "colors": {}},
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
    # legless: keep everything above the cut plane (live boolean after the armature deform)
    cut_z = height * sp["cut"]
    bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0, cut_z + 5))
    box = bpy.context.active_object
    box.scale = (20, 20, 10); box.hide_render = True
    for o in meshes:
        b = o.modifiers.new("legless", "BOOLEAN"); b.operation = "INTERSECT"; b.object = box; b.solver = "EXACT"
    S3.shadow_disc(root, sp["length"] * 0.2, sp["length"] * 0.42)
    act = bpy.data.actions.get("Walk")
    arm.animation_data_create()
    arm.animation_data.action = act
    # Blender 5 slotted actions: bind the first slot if needed
    if hasattr(arm.animation_data, "action_slot") and act.slots:
        arm.animation_data.action_slot = act.slots[0]
    return root, act


def shoot(name, sp, frames=4):
    S.reset(); S.MATS.clear()
    root, act = build(sp)
    size = sp["frame_m"]
    S.camera(int(size * S3.PPM), size, sp["target_z"])
    f0, f1 = act.frame_range
    sc = bpy.context.scene
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(OUT, name + ".blend"))
    for d, yaw in S.DIRS.items():
        root.rotation_euler = Euler((0, 0, math.radians(yaw)))  # the pack faces +Y; our front is -Y
        for f in range(frames):
            sc.frame_set(int(round(f0 + (f1 - f0) * f / frames)))
            S3.render_passes(os.path.join(OUT, f"{name}_{d}_{f}"))


def main():
    os.makedirs(OUT, exist_ok=True)
    only = os.environ.get("LR_ONLY", "cow,deer")
    for n in only.split(","):
        shoot(n, SPECIES[n])


if __name__ == "__main__":
    main()
