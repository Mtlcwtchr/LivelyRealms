"""LR-179: render 1 m wall modules from the Quaternius Medieval Village MegaKit (CC0) in 8 views.

Run headless (see README.md):
  blender -b --factory-startup -P render_walls.py -- <kit glTF dir> <out dir>

Writes for every module and view k (0..7):
  <out>/<module>_<k>.png       colour, transparent background, no AA
  <out>/<module>_<k>_mask.png  part mask: R=wall body, G=opening (window/door/frame), for the outline
  <out>/anchors.json           pixel of the module's ground centre in each raw render
"""
import bpy, bmesh, sys, os, json, math
from mathutils import Vector, Matrix
from bpy_extras.object_utils import world_to_camera_view

argv = sys.argv[sys.argv.index('--') + 1:]
KIT, OUT = argv[0], argv[1]
ONLY = argv[2].split(',') if len(argv) > 2 else None
os.makedirs(OUT, exist_ok=True)

PX_PER_M = 16
PITCH = 42.0
VSCALE = 1.4
HALF = 0.5 + 1.0 / 16.0          # 1 m module + 1/16 m overlap at each end
W, H = 48, 96                    # raw canvas, cropped later by the filter
ANCHOR_PX = (24, 80)             # where the origin lands in the raw canvas (x right, y down)

# kind -> kit pieces; material -> how the kit materials are recoloured.
# Each piece: (gltf name, x offset, role) role 'wall' or 'open' (openings get the outline).
PIECES = {
    'wall':   [('{wall}', 0.0, 'wall')],
    'window': [('{win}', 0.0, 'wall'), ('Window_Thin_Round1', 0.0, 'open')],
    'door':   [('{door}', 0.0, 'wall'), ('Door_1_Flat', -0.536, 'open')],
}
MATERIALS = {
    # wood: no log/plank wall in the kit -> plaster walls with the plaster retextured as boards
    'wood':  dict(wall='Wall_Plaster_Straight', win='Wall_Plaster_Window_Thin_Round',
                  door='Wall_Plaster_Door_Flat',
                  retex={'MI_Plaster': 'planks', 'MI_Brick': 'planks_dark', 'MI_RockTrim': 'planks_dark'}),
    'daub':  dict(wall='Wall_Plaster_WoodGrid', win='Wall_Plaster_Window_Thin_Round',
                  door='Wall_Plaster_Door_Flat', retex={}),
    'stone': dict(wall='Wall_UnevenBrick_Straight', win='Wall_UnevenBrick_Window_Thin_Round',
                  door='Wall_UnevenBrick_Door_Flat', retex={'MI_Plaster': 'stone_tint'}),
}
# door holes in the kit are ~1.1 m wide: squeeze the door module along X before the crop
XSCALE = {'wall': 1.0, 'window': 1.0, 'door': 0.62}


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)


def import_piece(name):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=os.path.join(KIT, name + '.gltf'))
    return [o for o in bpy.data.objects if o not in before and o.type == 'MESH']


def plank_material(name, dark):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    nt = m.node_tree
    bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
    tc = nt.nodes.new('ShaderNodeTexCoord')
    wave = nt.nodes.new('ShaderNodeTexWave')
    wave.wave_type = 'BANDS'
    wave.bands_direction = 'Z'
    wave.inputs['Scale'].default_value = 0.75   # ~0.3 m boards after the 1.4 stretch
    wave.inputs['Distortion'].default_value = 0.3
    wave.inputs['Detail'].default_value = 1.0
    ramp = nt.nodes.new('ShaderNodeValToRGB')
    e = ramp.color_ramp.elements
    if dark:
        e[0].color = (0.10, 0.055, 0.03, 1); e[1].color = (0.20, 0.11, 0.055, 1)
    else:
        e[0].color = (0.16, 0.085, 0.04, 1); e[1].color = (0.38, 0.22, 0.11, 1)
    e[0].position = 0.12; e[1].position = 0.30
    nt.links.new(tc.outputs['Object'], wave.inputs['Vector'])
    nt.links.new(wave.outputs['Fac'], ramp.inputs['Fac'])
    nt.links.new(ramp.outputs['Color'], bsdf.inputs['Base Color'])
    bsdf.inputs['Roughness'].default_value = 0.9
    return m


def tint_material(src, rgb):
    m = src.copy()
    nt = m.node_tree
    bsdf = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
    mix = nt.nodes.new('ShaderNodeMix')
    mix.data_type = 'RGBA'; mix.blend_type = 'MULTIPLY'
    mix.inputs['Factor'].default_value = 1.0
    link = next((l for l in nt.links if l.to_socket == bsdf.inputs['Base Color']), None)
    if link:
        nt.links.new(link.from_socket, mix.inputs['A'])
    mix.inputs['B'].default_value = (*rgb, 1)
    nt.links.new(mix.outputs['Result'], bsdf.inputs['Base Color'])
    return m


def retexture(objs, table):
    cache = {}
    for o in objs:
        for slot in o.material_slots:
            if not slot.material:
                continue
            base = slot.material.name.split('.')[0]
            how = table.get(base)
            if not how:
                continue
            if how not in cache:
                if how == 'planks':
                    cache[how] = plank_material('LR_planks', False)
                elif how == 'planks_dark':
                    cache[how] = plank_material('LR_planks_dark', True)
                elif how == 'stone_tint':
                    cache[how] = tint_material(slot.material, (0.78, 0.76, 0.72))
            slot.material = cache[how]


def cap_spans(segs, step=0.02):
    """Rasterise the cut profile (segments in the Y-Z plane) into horizontal spans."""
    zs = [z for s in segs for (_, z) in s]
    z0, z1 = min(zs), max(zs)
    rows = []
    n = max(1, int(math.ceil((z1 - z0) / step)))
    for i in range(n):
        za, zb = z0 + i * step, min(z1, z0 + (i + 1) * step)
        ys = []
        for (ya, a), (yb, b) in segs:
            lo, hi = min(a, b), max(a, b)
            if hi < za or lo > zb:
                continue
            if abs(b - a) < 1e-6:
                ys += [ya, yb]
            else:
                for z in (max(za, lo), min(zb, hi)):
                    t = (z - a) / (b - a)
                    ys.append(ya + t * (yb - ya))
        if ys:
            rows.append([za, zb, min(ys), max(ys)])
    merged = []
    for r in rows:
        if merged and abs(merged[-1][2] - r[2]) < 0.015 and abs(merged[-1][3] - r[3]) < 0.015 \
                and abs(merged[-1][1] - r[0]) < 1e-6:
            merged[-1][1] = r[1]
        else:
            merged.append(r)
    return merged


def crop_x(obj, half):
    """Cut the kit piece to |x| <= half and close the cut with a stepped end cap."""
    me = obj.data
    bm = bmesh.new(); bm.from_mesh(me)
    counts = {}
    for f in bm.faces:
        counts[f.material_index] = counts.get(f.material_index, 0) + f.calc_area()
    body_mat = max(counts, key=counts.get) if counts else 0
    for sign in (1, -1):
        geom = bm.verts[:] + bm.edges[:] + bm.faces[:]
        res = bmesh.ops.bisect_plane(bm, geom=geom, plane_co=(sign * half, 0, 0),
                                     plane_no=(sign, 0, 0), clear_outer=True)
        cut = [e for e in res['geom_cut'] if isinstance(e, bmesh.types.BMEdge)]
        if not cut:
            continue
        segs = [((e.verts[0].co.y, e.verts[0].co.z), (e.verts[1].co.y, e.verts[1].co.z)) for e in cut]
        x = sign * half
        for za, zb, ya, yb in cap_spans(segs):
            vs = [bm.verts.new((x, ya, za)), bm.verts.new((x, yb, za)),
                  bm.verts.new((x, yb, zb)), bm.verts.new((x, ya, zb))]
            if sign < 0:
                vs.reverse()
            f = bm.faces.new(vs)
            f.material_index = body_mat
    bm.normal_update()
    bm.to_mesh(me); bm.free()


def build(material, kind):
    spec = MATERIALS[material]
    parts = {'wall': [], 'open': []}
    for gname, dx, role in PIECES[kind]:
        gname = gname.format(**spec)
        objs = import_piece(gname)
        for o in objs:
            o.location.x += dx
        parts[role] += objs
    allo = parts['wall'] + parts['open']
    retexture(allo, spec['retex'])
    # apply transforms, squeeze X, crop to 1 m + overlap, stretch Z
    bpy.ops.object.select_all(action='DESELECT')
    for o in allo:
        o.select_set(True)
    bpy.context.view_layer.objects.active = allo[0]
    bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
    lo_y, hi_y = 1e9, -1e9
    for o in parts['wall']:
        for v in o.data.vertices:
            lo_y = min(lo_y, v.co.y); hi_y = max(hi_y, v.co.y)
    cy = 0.5 * (lo_y + hi_y)
    sx = XSCALE[kind]
    for o in allo:
        o.data.transform(Matrix.Translation((0, -cy, 0)))
        o.data.transform(Matrix.Diagonal((sx, 1, VSCALE, 1)))
        crop_x(o, HALF)
    for o in parts['open']:
        o.pass_index = 2
    for o in parts['wall']:
        o.pass_index = 1
    return parts


def setup_scene():
    sc = bpy.context.scene
    r = sc.render
    for eng in ('BLENDER_EEVEE', 'BLENDER_EEVEE_NEXT'):
        try:
            r.engine = eng
            break
        except TypeError:
            continue
    r.resolution_x, r.resolution_y, r.resolution_percentage = W, H, 100
    r.film_transparent = True
    r.filter_size = 0.0
    r.image_settings.file_format = 'PNG'
    r.image_settings.color_mode = 'RGBA'
    sc.view_settings.view_transform = 'Standard'
    try:
        sc.eevee.taa_render_samples = 1
    except Exception:
        pass
    world = bpy.data.worlds.new('W'); sc.world = world
    world.use_nodes = True
    bg = next(n for n in world.node_tree.nodes if n.type == 'BACKGROUND')
    bg.inputs['Color'].default_value = (0.4, 0.4, 0.4, 1)
    bg.inputs['Strength'].default_value = 1.0
    sun_d = bpy.data.lights.new('Sun', 'SUN'); sun_d.energy = 3.2
    sun_d.angle = math.radians(1.0)
    sun = bpy.data.objects.new('Sun', sun_d); sc.collection.objects.link(sun)
    to_sun = Vector((0.75, 0.3, 0.62)).normalized()
    sun.rotation_euler = Vector((0, 0, 1)).rotation_difference(to_sun).to_euler()
    cam_d = bpy.data.cameras.new('Cam'); cam_d.type = 'ORTHO'
    cam_d.sensor_fit = 'HORIZONTAL'; cam_d.ortho_scale = W / PX_PER_M
    cam_d.clip_start = 0.1; cam_d.clip_end = 100
    cam = bpy.data.objects.new('Cam', cam_d); sc.collection.objects.link(cam)
    sc.camera = cam
    return cam


def place_camera(cam, k):
    yaw = -math.radians(45 * k)            # clockwise seen from above
    cam.rotation_euler = (math.radians(90 - PITCH), 0, yaw)
    bpy.context.view_layer.update()
    rot = cam.rotation_euler.to_matrix()
    fwd = rot @ Vector((0, 0, -1)); up = rot @ Vector((0, 1, 0)); right = rot @ Vector((1, 0, 0))
    dx = (ANCHOR_PX[0] - W / 2) / PX_PER_M
    dy = (ANCHOR_PX[1] - H / 2) / PX_PER_M
    cam.location = -fwd * 30 + up * dy - right * dx
    bpy.context.view_layer.update()
    p = world_to_camera_view(bpy.context.scene, cam, Vector((0, 0, 0)))
    return [p.x * W, (1 - p.y) * H]


def mask_materials(parts):
    mats = {}
    for role, col in (('wall', (1, 0, 0, 1)), ('open', (0, 1, 0, 1))):
        m = bpy.data.materials.new('mask_' + role); m.use_nodes = True
        nt = m.node_tree
        for n in list(nt.nodes):
            nt.nodes.remove(n)
        em = nt.nodes.new('ShaderNodeEmission'); em.inputs['Color'].default_value = col
        out = nt.nodes.new('ShaderNodeOutputMaterial')
        nt.links.new(em.outputs[0], out.inputs['Surface'])
        mats[role] = m
    saved = {}
    for role, objs in parts.items():
        for o in objs:
            saved[o.name] = [s.material for s in o.material_slots]
            for s in o.material_slots:
                s.material = mats[role]
    return saved


def restore(saved):
    for name, mats in saved.items():
        o = bpy.data.objects[name]
        for s, m in zip(o.material_slots, mats):
            s.material = m


anchors = {}
for material in MATERIALS:
    for kind in PIECES:
        mod = f'{material}_{kind}'
        if ONLY and mod not in ONLY:
            continue
        reset()
        cam = setup_scene()
        parts = build(material, kind)
        anchors[mod] = []
        for k in range(8):
            anchors[mod].append(place_camera(cam, k))
            bpy.context.scene.render.filepath = os.path.join(OUT, f'{mod}_{k}.png')
            bpy.ops.render.render(write_still=True)
        saved = mask_materials(parts)
        sc = bpy.context.scene
        next(n for n in sc.world.node_tree.nodes if n.type == 'BACKGROUND') \
            .inputs['Strength'].default_value = 0.0
        for k in range(8):
            place_camera(cam, k)
            sc.render.filepath = os.path.join(OUT, f'{mod}_{k}_mask.png')
            bpy.ops.render.render(write_still=True)
        restore(saved)
        print('## done', mod)

old = {}
ap = os.path.join(OUT, 'anchors.json')
if os.path.exists(ap):
    old = json.load(open(ap))
old.update(anchors)
json.dump(old, open(ap, 'w'), indent=1)
