"""LR-250: a hand-polished .blend (models/pawn_*.blend) -> a binary glTF (.glb) the 2D client loads.

What goes in: every mesh and empty of the file with its parent and its local matrix (the rig the client
moves: root > body > head, hand_l, hand_r; face_* empties under the head), each mesh with its modifiers
applied (subsurf capped at LR_SUBSURF_MAX=1 level, solidify, cloth smooth), smooth normals and a colour per vertex taken from its material
(our materials are flat emission colours; a Color Ramp over the object's Z, like the chiton's hem, is
evaluated per vertex). Colours are linear (glTF COLOR_0), one primitive per material; the material name
goes into the glTF material, so the client knows the skin (faces are lit flat on it).

Axes: glTF is Y up, Blender Z up: (x, y, z) -> (x, z, -y); the model faces Blender -Y, which becomes
glTF +Z (the client's south, towards the camera).

  python export_gltf.py models/pawn_base.blend out.glb [hide1,hide2]
"""
import json
import os
import struct
import sys

import bpy
from mathutils import Matrix

C = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))  # Blender -> glTF
CI = C.inverted()
SUBSURF_MAX = int(os.environ.get("LR_SUBSURF_MAX", "1"))


def load(src, hide):
    for o in list(bpy.data.objects):
        bpy.data.objects.remove(o)
    with bpy.data.libraries.load(src, link=False) as (s, d):
        d.objects = list(s.objects)
    keep = []
    for o in d.objects:
        if o is None or o.type not in ("MESH", "EMPTY") or o.name.split(".")[0] in hide:
            continue
        bpy.context.scene.collection.objects.link(o)
        for md in getattr(o, "modifiers", []):
            if md.type == "SUBSURF":  # the client renders 64-96 px/m: one level is plenty, the file stays small
                md.levels = min(md.levels, SUBSURF_MAX)
        keep.append(o)
    bpy.context.view_layer.update()
    return keep


def ramp_chain(mat):
    """emission colour of a material: a constant, or (z0, z1, steps, ramp elements, interpolation) when it is
    Object Z -> Map Range -> Color Ramp"""
    if not mat or not mat.node_tree:
        return ("const", tuple(mat.diffuse_color[:3]) if mat else (0.8, 0.8, 0.8))
    nt = mat.node_tree
    em = next((n for n in nt.nodes if n.type == "EMISSION"), None)
    if em is None:
        bs = next((n for n in nt.nodes if n.type == "BSDF_PRINCIPLED"), None)
        return ("const", tuple(bs.inputs["Base Color"].default_value[:3]) if bs else (0.8, 0.8, 0.8))
    ci = em.inputs["Color"]
    if not ci.is_linked:
        return ("const", tuple(ci.default_value[:3]))
    rn = ci.links[0].from_node
    if rn.type != "VALTORGB":
        return ("const", (0.8, 0.8, 0.8))
    mr = rn.inputs["Fac"].links[0].from_node if rn.inputs["Fac"].is_linked else None
    z0, z1, steps = 0.0, 1.0, 0.0
    if mr is not None and mr.type == "MAP_RANGE":
        z0, z1 = mr.inputs["From Min"].default_value, mr.inputs["From Max"].default_value
        if mr.interpolation_type == "STEPPED":
            steps = mr.inputs["Steps"].default_value
    els = [(e.position, tuple(e.color[:3])) for e in rn.color_ramp.elements]
    return ("ramp", z0, z1, steps, els, rn.color_ramp.interpolation)


def colour_at(ch, z):
    if ch[0] == "const":
        return ch[1]
    _, z0, z1, steps, els, interp = ch
    t = (z - z0) / (z1 - z0) if z1 != z0 else 0.0
    if steps > 0:
        t = int(t * steps) / steps
    t = min(max(t, 0.0), 1.0)
    out = els[0][1]
    for i, (p, c) in enumerate(els):
        if t >= p:
            out = c
            if interp != "CONSTANT" and i + 1 < len(els) and els[i + 1][0] > p:
                p2, c2 = els[i + 1]
                k = min(max((t - p) / (p2 - p), 0.0), 1.0)
                out = tuple(a * (1 - k) + b * k for a, b in zip(c, c2))
    return out


class Bin:
    def __init__(self):
        self.data = bytearray(); self.views = []; self.accs = []

    def add(self, fmt, rows, kind, comp, target, minmax=False):
        while len(self.data) % 4:
            self.data += b"\0"
        off = len(self.data)
        for r in rows:
            self.data += struct.pack(fmt, *r) if isinstance(r, tuple) else struct.pack(fmt, r)
        self.views.append({"buffer": 0, "byteOffset": off, "byteLength": len(self.data) - off, "target": target})
        a = {"bufferView": len(self.views) - 1, "componentType": comp, "count": len(rows), "type": kind}
        if minmax:
            a["min"] = [min(r[i] for r in rows) for i in range(3)]
            a["max"] = [max(r[i] for r in rows) for i in range(3)]
        self.accs.append(a)
        return len(self.accs) - 1


def mesh_of(o, b, mats):
    dg = bpy.context.evaluated_depsgraph_get()
    ev = o.evaluated_get(dg)
    me = ev.to_mesh()
    me.calc_loop_triangles()
    sn = [tuple(v.normal) for v in me.vertices]  # smooth vertex normals
    chains = [ramp_chain(m) for m in (me.materials or [None])]
    prims = []
    by_mat = {}
    for t in me.loop_triangles:
        by_mat.setdefault(t.material_index, []).append(t)
    for mi, tris in sorted(by_mat.items()):
        ch = chains[min(mi, len(chains) - 1)]
        mname = me.materials[mi].name if me.materials and me.materials[mi] else "default"
        remap, pos, nrm, col, idx = {}, [], [], [], []
        for t in tris:
            for vi in t.vertices:
                if vi not in remap:
                    remap[vi] = len(pos)
                    co = me.vertices[vi].co
                    p = C @ co.to_4d()
                    n = (C.to_3x3() @ __import__("mathutils").Vector(sn[vi])).normalized()
                    pos.append((p.x, p.y, p.z)); nrm.append((n.x, n.y, n.z))
                    col.append(tuple(float(c) for c in colour_at(ch, co.z)))
                idx.append(remap[vi])
        if mname not in mats:
            mats[mname] = len(mats)
        prims.append({
            "attributes": {
                "POSITION": b.add("<3f", pos, "VEC3", 5126, 34962, minmax=True),
                "NORMAL": b.add("<3f", nrm, "VEC3", 5126, 34962),
                "COLOR_0": b.add("<3f", col, "VEC3", 5126, 34962),
            },
            "indices": b.add("<I", idx, "SCALAR", 5125, 34963),
            "material": mats[mname],
        })
    ev.to_mesh_clear()
    return {"name": o.name, "primitives": prims}


def export(src, dst, hide):
    objs = load(src, hide)
    b, mats, meshes, nodes = Bin(), {}, [], []
    index = {o.name: i for i, o in enumerate(objs)}
    for o in objs:
        m = C @ o.matrix_local @ CI if o.parent else C @ o.matrix_world @ CI
        nd = {"name": o.name, "matrix": [m[r][c] for c in range(4) for r in range(4)]}
        if o.type == "MESH":
            meshes.append(mesh_of(o, b, mats)); nd["mesh"] = len(meshes) - 1
        kids = [index[c.name] for c in o.children if c.name in index]
        if kids:
            nd["children"] = kids
        nodes.append(nd)
    roots = [index[o.name] for o in objs if o.parent is None or o.parent.name not in index]
    g = {
        "asset": {"version": "2.0", "generator": "LivelyRealms proc3d/export_gltf.py"},
        "scene": 0, "scenes": [{"nodes": roots}], "nodes": nodes, "meshes": meshes,
        "materials": [{"name": n, "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1]}} for n in mats],
        "buffers": [{"byteLength": len(b.data)}], "bufferViews": b.views, "accessors": b.accs,
    }
    js = json.dumps(g, separators=(",", ":")).encode()
    js += b" " * ((4 - len(js) % 4) % 4)
    bn = bytes(b.data) + b"\0" * ((4 - len(b.data) % 4) % 4)
    with open(dst, "wb") as f:
        f.write(struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(bn)))
        f.write(struct.pack("<II", len(js), 0x4E4F534A)); f.write(js)
        f.write(struct.pack("<II", len(bn), 0x004E4942)); f.write(bn)
    print(dst, len(nodes), "nodes", sum(len(m["primitives"]) for m in meshes), "prims", len(bn), "bytes")


if __name__ == "__main__":
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
    export(args[0], args[1], set(filter(None, (args[2] if len(args) > 2 else "").split(","))))
