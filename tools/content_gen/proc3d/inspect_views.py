"""LR-251: quick shaded views of a pawn .blend for polishing (workbench, studio light, material colours).

  blender -b --factory-startup -P inspect_views.py -- pawn.blend out_prefix [zoom_z zoom_size]
writes <out_prefix>_{front,q34,side,back}.png; stitch with pawn_sheet or look at them one by one.
"""
import math
import sys

import bpy
from mathutils import Euler

argv = sys.argv[sys.argv.index("--") + 1:]
src, out = argv[0], argv[1]
tz = float(argv[2]) if len(argv) > 2 else 0.75
size = float(argv[3]) if len(argv) > 3 else 1.7
bpy.ops.wm.open_mainfile(filepath=src)
sc = bpy.context.scene
for o in list(sc.objects):
    if o.type == "CAMERA" or o.name.startswith("shadow"):
        bpy.data.objects.remove(o)
for m in bpy.data.materials:
    if not m.use_nodes:
        continue
    e = next((n for n in m.node_tree.nodes if n.type == "EMISSION"), None)
    rgb = next((n for n in m.node_tree.nodes if n.type == "RGB"), None)
    if e and not e.inputs["Color"].is_linked:
        m.diffuse_color = e.inputs["Color"].default_value
    elif rgb:
        m.diffuse_color = rgb.outputs[0].default_value
try:
    sc.render.engine = "BLENDER_WORKBENCH"
except TypeError as ex:
    print(ex)
sh = sc.display.shading
sh.light = "STUDIO"
sh.color_type = "MATERIAL"
sh.show_cavity = True
sh.cavity_type = "BOTH"
sh.show_object_outline = False
sc.render.film_transparent = False
sc.render.resolution_x = sc.render.resolution_y = 420
cam = bpy.data.cameras.new("cam")
cam.type = "ORTHO"
cam.ortho_scale = size
co = bpy.data.objects.new("cam", cam)
sc.collection.objects.link(co)
sc.camera = co
pitch = float(argv[4]) if len(argv) > 4 else 9.0   # 38 = the game's oblique camera
for name, yaw in (("front", 0), ("q34", 40), ("side", 90), ("back", 180)):
    a = math.radians(yaw)
    d = 5
    p = math.radians(pitch)
    co.location = (d * math.cos(p) * math.sin(a), -d * math.cos(p) * math.cos(a), tz + d * math.sin(p))
    co.rotation_euler = Euler((math.radians(90 - pitch), 0, a))
    sc.render.filepath = f"{out}_{name}.png"
    bpy.ops.render.render(write_still=True)
