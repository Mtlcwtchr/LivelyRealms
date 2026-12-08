"""LR-251: export the dressed culture pawns (outfits.py .blend files) to glTF layers + a data manifest.

Every pawn is cut into layers by slot: body (per sex, with the face anchors), hair, beard, hat, garment, cape,
jewel (headband, collar, torc, brooches, beads). Shared pieces are written once (hair_<style>_<sex>,
beard_<style>, body_<sex>); the rest are per pawn. Meshes are in the rest pose, in pawn space (Blender Z-up,
the exporter turns them to glTF Y-up), modifiers applied; "attach" says which node of the body a layer
follows (head/body). Colours are flat dyes: a plain dye becomes a material named after the dye
(baseColor = the dye), a woven or banded cloth is baked into a small embedded texture (material "<id>_<part>").
skin and hair materials are named "skin"/"hair" so the game can tint them per pawn.

  blender -b --factory-startup -P export_layers.py -- recipes/pawn_outfits.json <blend_dir> <glb_dir> <manifest.json>
"""
import json
import os
import sys

import bpy

argv = sys.argv[sys.argv.index("--") + 1:]
REC, BLEND_DIR, GLB_DIR, MANIFEST = argv[:4]
R = json.load(open(REC, encoding="utf-8"))
DYES = {**R["dyes"], **R["skins"]}

BODY = {"root", "body", "head", "hand_l", "hand_r", "thumb_l", "thumb_r", "nose", "ear_l", "ear_r"}
HAIR = {"hair", "locks", "bun", "braid"}
BEARD = {"beard", "beard_curl", "beard_braid", "moustache"}
HAT = {"hat", "hat_trim", "hat_tip"}
GARMENT = {"chiton", "belt", "knot", "knot_end", "fibula", "fur_hem", "plaque"}
CAPE = {"cape", "fur_collar"}
JEWEL = {"collar", "torc", "torc_end", "bead", "headband", "band"}
SEX = {"fem": "female", "male": "male"}
TMP = os.path.join(os.path.abspath(GLB_DIR), "_bake")


def base(o):
    return o.name.split(".")[0]


def srgb(c):
    return [round(255 * (12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055)) for v in c[:3]]


def dye_of(rgb, fallback=None):
    best = min(DYES.items(), key=lambda kv: sum(abs(a - b) for a, b in zip(kv[1], rgb)))
    return best[0] if sum(abs(a - b) for a, b in zip(best[1], rgb)) <= 6 else fallback or "rgb_%d_%d_%d" % tuple(rgb)


def spec_dyes(v):
    """dye names a recipe piece (garment, cape, collar...) uses"""
    if isinstance(v, str):
        return {v} if v in DYES else set()
    if isinstance(v, dict):
        return set().union(*[spec_dyes(x) for x in v.values()]) if v else set()
    if isinstance(v, list):
        return set().union(*[spec_dyes(x) for x in v]) if v else set()
    return set()


def flat_color(m):
    """the dye of a plain emission material, None for a patterned (node graph) one"""
    if not m or not m.use_nodes:
        return None
    nodes = [n for n in m.node_tree.nodes if n.type not in ("OUTPUT_MATERIAL",)]
    if len(nodes) == 1 and nodes[0].type == "EMISSION" and not nodes[0].inputs["Color"].is_linked:
        return srgb(nodes[0].inputs["Color"].default_value)
    return None


def principled(name, rgb=None, vcol=None):
    m = next((m for m in bpy.data.materials if m.get("lr_export") == name), None)
    if m:
        return m
    m = bpy.data.materials.new(name)
    m["lr_export"] = name
    m.use_nodes = True
    nt = m.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    bs = nt.nodes.new("ShaderNodeBsdfPrincipled")
    out = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(bs.outputs[0], out.inputs[0])
    bs.inputs["Roughness"].default_value = 0.9
    if vcol:     # a baked texture
        a = nt.nodes.new("ShaderNodeTexImage")
        a.image = vcol
        a.interpolation = "Closest"
        nt.links.new(a.outputs["Color"], bs.inputs["Base Color"])
    else:
        lin = [c / 255.0 for c in rgb]
        lin = [(c / 12.92) if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4 for c in lin]
        bs.inputs["Base Color"].default_value = (*lin, 1)
    return m


MAX_FACES = 4000   # per object: a game pawn is ~40-100 px tall, the layers stay a few MB in all


def apply_modifiers(objs):
    """bake every modifier except the subdivision (the game smooths by normals), then collapse dense meshes"""
    for o in objs:
        if o.type == "MESH":
            for m in [m for m in o.modifiers if m.type == "SUBSURF"]:
                o.modifiers.remove(m)
    bpy.context.view_layer.update()
    dg = bpy.context.evaluated_depsgraph_get()
    for o in objs:
        if o.type == "MESH" and o.modifiers:
            me = bpy.data.meshes.new_from_object(o.evaluated_get(dg))
            o.modifiers.clear()
            o.data = me
    for o in objs:
        if o.type == "MESH" and len(o.data.polygons) > MAX_FACES:
            d = o.modifiers.new("dec", "DECIMATE")
            d.ratio = MAX_FACES / len(o.data.polygons)
            bpy.context.view_layer.update()
            me = bpy.data.meshes.new_from_object(o.evaluated_get(bpy.context.evaluated_depsgraph_get()))
            o.modifiers.clear()
            o.data = me


def bake_cloth(o, name, tmp_dir, size=512):
    """bake the emission of a patterned cloth material (object-space bands, checks, fringe) into a small
    texture on a smart UV unwrap of the low mesh: the pattern stays crisp whatever the vertex density"""
    sc = bpy.context.scene
    sc.render.engine = "CYCLES"
    sc.cycles.samples = 1
    sc.cycles.device = "CPU"
    bpy.ops.object.select_all(action="DESELECT")
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    if not o.data.uv_layers:
        o.data.uv_layers.new(name="UVMap")
    bpy.ops.object.mode_set(mode="EDIT")
    bpy.ops.mesh.select_all(action="SELECT")
    bpy.ops.uv.smart_project(angle_limit=1.15, island_margin=0.02)
    bpy.ops.object.mode_set(mode="OBJECT")
    img = bpy.data.images.new(name, size, size)
    m = o.active_material
    tn = m.node_tree.nodes.new("ShaderNodeTexImage")
    tn.image = img
    m.node_tree.nodes.active = tn
    sc.render.bake.target = "IMAGE_TEXTURES"
    sc.render.bake.margin = 24          # bleed the islands far: no background shows at the seams
    sc.render.bake.margin_type = "EXTEND"
    bpy.ops.object.bake(type="EMIT", target="IMAGE_TEXTURES", margin=24)
    img.filepath_raw = os.path.join(tmp_dir, name + ".png")
    img.file_format = "PNG"
    img.save()
    return img


def convert_materials(objs, layer_id):
    """emission dyes -> principled baseColor materials named by dye; patterns baked to small textures"""
    used = []
    for o in objs:
        if o.type != "MESH":
            continue
        for slot in o.material_slots:
            m = slot.material
            if m is None or m.get("lr_export"):
                continue
            rgb = flat_color(m)
            if rgb is not None:
                own = m.name[len("src_"):].split(".")[0]
                name = "skin" if own.startswith("skin") else "hair" if own.startswith("hair") else dye_of(rgb, own)
                slot.material = principled(name, rgb=rgb)
                used.append(dye_of(rgb, own) if name in ("skin", "hair") else name)
            else:
                nm = f"{layer_id}_{base(o)}"
                slot.material = principled(nm, vcol=bake_cloth(o, nm, TMP))
    return used


def unparent_keep(objs):
    for o in objs:
        mw = o.matrix_world.copy()
        o.parent = None
        o.matrix_world = mw


def join(objs, name):
    meshes = sorted([o for o in objs if o.type == "MESH"], key=lambda o: -len(o.data.polygons))
    for o in meshes:     # one shared UV map name, or the join drops the baked cloth's UVs
        if not o.data.uv_layers:
            o.data.uv_layers.new(name="UVMap")
        o.data.uv_layers[0].name = "UVMap"
    bpy.ops.object.select_all(action="DESELECT")
    for o in meshes:
        o.select_set(True)
    bpy.context.view_layer.objects.active = meshes[0]
    if len(meshes) > 1:
        bpy.ops.object.join()
    j = bpy.context.view_layer.objects.active
    textured = any(n.type == "TEX_IMAGE" for m in j.data.materials if m for n in m.node_tree.nodes)
    if not textured:     # plain dyes: no UVs (they only split vertices and grow the file)
        while j.data.uv_layers:
            j.data.uv_layers.remove(j.data.uv_layers[0])
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    j.name = j.data.name = name
    return j


def export(objs, path):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    kw = dict(filepath=path, export_format="GLB", use_selection=True, export_apply=True, export_yup=True,
              export_materials="EXPORT", export_animations=False, export_cameras=False, export_lights=False)
    props = bpy.ops.export_scene.gltf.get_rna_type().properties.keys()
    if "export_image_format" in props:
        kw["export_image_format"] = "AUTO"
    bpy.ops.export_scene.gltf(**{k: v for k, v in kw.items() if k in props or k == "filepath"})


def layer_spec(o_rec):
    """slot -> (layer id, object basenames, attach) for one pawn recipe"""
    sex, oid = o_rec["base"], o_rec["id"]
    hs = o_rec["hair"]["style"]
    spec = {"body": (f"body_{sex}", BODY, "root"), "hair": (f"hair_{hs}_{sex}", HAIR, "head")}
    b = o_rec.get("beard", {"style": "short"} if sex == "male" else None)
    if sex == "male" and b and b.get("style") != "none":
        spec["beard"] = (f"beard_{b['style']}", BEARD, "head")
    if o_rec.get("hat"):
        spec["hat"] = (f"hat_{oid}", HAT, "head")
    spec["garment"] = (f"garment_{oid}", GARMENT, "body")
    if o_rec.get("cape"):
        spec["cape"] = (f"cape_{oid}", CAPE | {"brooch"}, "body")
    spec["jewel"] = (f"jewel_{oid}", JEWEL | (set() if o_rec.get("cape") else {"brooch"}), "body")
    return spec


def main():
    os.makedirs(TMP, exist_ok=True)
    repo = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(MANIFEST))))   # <repo>/content/art3d/x.json
    rel = os.path.relpath(os.path.abspath(GLB_DIR), repo).replace("\\", "/")
    layers, pawns, done = {}, [], set()
    for o_rec in R["outfits"]:
        oid = o_rec["id"]
        src = os.path.join(BLEND_DIR, oid + ".blend")
        if not os.path.exists(src):
            print("LR251 skip (no blend)", oid)
            continue
        pawn = {"id": oid, "belt": o_rec["belt"], "sex": SEX[o_rec["base"]], "layers": [],
                "tints": {"skin": o_rec["skin"], "hair": o_rec["hair"].get("color", "hair_dark")}}
        for slot, (lid, names, attach) in layer_spec(o_rec).items():
            pawn["layers"].append(lid)
            if lid in done:
                continue
            bpy.ops.wm.open_mainfile(filepath=src)
            for m in list(bpy.data.materials):     # free the dye names for the exported materials
                m.name = "src_" + m.name
            objs = [o for o in bpy.data.objects if base(o) in names]
            if slot == "body":    # the skeleton-ish hierarchy and the face anchors stay
                objs += [o for o in bpy.data.objects if o.type == "EMPTY" and o.name.startswith("face_")]
            if not any(o.type == "MESH" for o in objs):
                pawn["layers"].remove(lid)
                continue
            apply_modifiers(objs)
            used = convert_materials(objs, lid)
            used += {"garment": spec_dyes(o_rec["garment"]), "cape": spec_dyes(o_rec.get("cape")),
                     "jewel": spec_dyes([o_rec.get(k) for k in ("collar", "torc", "brooches", "headband")])}.get(slot, [])
            if slot == "body":
                export_objs = objs
            else:
                unparent_keep(objs)
                export_objs = [join(objs, lid)]
            fn = f"{lid}.glb"
            export(export_objs, os.path.join(GLB_DIR, fn))
            done.add(lid)
            shared = lid.startswith(("body_", "hair_", "beard_"))
            layers[lid] = {
                "file": f"{rel}/{fn}", "slot": slot,
                "sex": SEX[o_rec["base"]] if slot != "beard" else "male",
                "belt": None if shared else o_rec["belt"], "culture": None if shared else oid.rsplit("_", 1)[0],
                "attach": attach, "dyes": sorted(set(used)),
                "tint": "skin" if slot == "body" else "hair" if slot in ("hair", "beard") else None,
            }
            print("LR251 glb", lid, flush=True)
        pawns.append(pawn)
    man = {
        "_doc": "LR-251: 3D pawn layers (glTF .glb, built by tools/content_gen/proc3d/export_layers.py from "
                "outfits.py). A pawn = its layers stacked in rest pose; attach = the body node a layer follows; "
                "tint = material retinted per pawn (skin/hair dye from pawns[].tints, colours in dyes). "
                "slot: body/hair/beard/hat/garment/cape/jewel.",
        "dyes": DYES,
        "layers": layers,
        "pawns": pawns,
    }
    os.makedirs(os.path.dirname(MANIFEST), exist_ok=True)
    with open(MANIFEST, "w", encoding="utf-8") as f:
        json.dump(man, f, ensure_ascii=False, indent=1)
    for f in os.listdir(TMP):
        os.remove(os.path.join(TMP, f))
    os.rmdir(TMP)
    print("LR251 manifest", MANIFEST, len(layers), "layers", len(pawns), "pawns")


if __name__ == "__main__":
    main()
