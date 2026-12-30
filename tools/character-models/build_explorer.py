"""Builds the walking player from the Microsoft Rocketbox Avatar Library.

Man, photo textures and motion capture come from
https://github.com/microsoft/Microsoft-Rocketbox (MIT licence, see
assets/characters/ROCKETBOX-LICENSE.txt). This script reduces the skeleton,
turns the recordings into loops on the spot that match Render's strides,
derives roughness and skin maps, and writes the GLB directly.

    blender -b -P tools/character-models/build_explorer.py -- \
        --rocketbox <checkout> --output assets/characters/explorer.glb
"""
import argparse
import json
import math
import struct
import sys
import tempfile
from pathlib import Path

import bpy
import numpy as np
from mathutils import Matrix

parser = argparse.ArgumentParser()
parser.add_argument('--rocketbox', required=True)
parser.add_argument('--output', required=True)
args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:])

ROOT = Path(args.rocketbox) / 'Assets'
AVATAR = ROOT / 'Avatars/Adults/Male_Adult_05'
MOTIONS = ROOT / 'Animations'
PREFIX = 'm009'
FPS = 30.0

# Recordings. Walk and run are one cycle of two steps each.
WALK = 'all_animations_max_motextr_xy/m_walk_fast_02.max.fbx'
RUN = 'all_animations_max_motextr_xy/m_run_fast_01.max.fbx'
IDLE = 'all_animations_max_motextr_static/m_idle_neutral_01.max.fbx'

# Blender (facing -Y, his right hand at -X) to the axes of all our GLBs:
# +X right, +Y up, +Z forwards. Render mirrors them back.
AXES = np.array([[-1.0, 0, 0], [0, 0, 1.0], [0, -1.0, 0]])


def our_name(bone):
    """'Bip01 L Finger12' to 'finger12_L'."""
    parts = bone.split()[1:]
    names = {'UpperArm': 'upper_arm', 'Toe0': 'toe'}
    if parts[0] in ('L', 'R'):
        return names.get(parts[1], parts[1].lower()) + '_' + parts[0]
    return parts[0].lower()


def load(path):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    bpy.ops.import_scene.fbx(filepath=str(path))
    return next(o for o in bpy.data.objects if o.type == 'ARMATURE')


def axes(matrix):
    """Rotation of a bone in our axes, without the scale of the FBX."""
    r = np.array(matrix.to_3x3().normalized())
    return AXES @ r @ AXES.T


# --- The man --------------------------------------------------------------------------------
rig = load(AVATAR / 'Export/Male_Adult_05.fbx')
# The face stays as it is, so all its bones become part of the head.
FACE = {b.name for b in rig.data.bones if b.parent and any(p.name == 'Bip01 Head' for p in b.parent_recursive)}
BONES = [b.name for b in rig.data.bones if b.name not in FACE]
PARENT = {b.name: (b.parent.name if b.parent else None) for b in rig.data.bones if b.name in BONES}
SLOT = {name: i for i, name in enumerate(BONES)}
rest_turn, rest_at = {}, {}
for name in BONES:
    world = rig.matrix_world @ rig.data.bones[name].matrix_local
    rest_turn[name] = axes(world)
    rest_at[name] = AXES @ np.array(world.translation)

skin = next(o for o in bpy.data.objects if o.type == 'MESH')
mesh = skin.data
mesh.calc_loop_triangles()
mesh.calc_normals_split()
to_world = np.array(skin.matrix_world)
turn_world = np.array(skin.matrix_world.to_3x3().normalized())
groups = {g.index: g.name for g in skin.vertex_groups}
bind = []
for vertex in mesh.vertices:
    shares = {}
    for entry in vertex.groups:
        name = groups[entry.group]
        slot = SLOT.get('Bip01 Head' if name in FACE else name)
        if slot is not None and entry.weight > 0:
            shares[slot] = shares.get(slot, 0) + entry.weight
    best = sorted(shares.items(), key=lambda e: -e[1])[:4]
    total = sum(w for _, w in best)
    best = [(s, w / total) for s, w in best] + [(0, 0.0)] * (4 - len(best))
    bind.append(best)
uv_layer = mesh.uv_layers.active.data
primitives = []
for index, slot in enumerate(skin.material_slots):
    seen, rows, triangles = {}, [], []
    for tri in mesh.loop_triangles:
        if tri.material_index != index:
            continue
        for corner in tri.loops:
            v = mesh.loops[corner].vertex_index
            normal = tuple(np.round(AXES @ turn_world @ np.array(mesh.loops[corner].normal), 5))
            uv = (round(uv_layer[corner].uv[0], 6), round(1 - uv_layer[corner].uv[1], 6))
            key = (v, normal, uv)
            if key not in seen:
                seen[key] = len(rows)
                at = AXES @ (to_world @ np.array([*mesh.vertices[v].co, 1]))[:3]
                rows.append((at, normal, uv, bind[v]))
            triangles.append(seen[key])
    primitives.append((slot.name.split('_')[-1], rows, triangles))
# --- Bush hat, our own, in the cloth of his trousers ------------------------------------------
def bush_hat():
    head = np.array([r[0] for name, rows, _ in primitives if name == 'head' for r in rows])
    top = head[:, 1].max()
    line = top - .072                       # where it sits: above brows and ears
    slab = head[np.abs(head[:, 1] - line) < .012]
    middle = (slab.max(axis=0) + slab.min(axis=0)) / 2
    half_x, half_z = (slab.max(axis=0) - slab.min(axis=0))[[0, 2]] / 2 + .007
    crown = top - line + .030
    tilt = math.radians(2)                  # a little into the face
    around = 72

    def brim(t, a):
        """Height of the brim: droops at front and back, sides rolled up."""
        return -.010 * t - .009 * t * t * math.cos(a) ** 2 + .024 * t * t * math.sin(a) ** 2 + .0025 * t * math.sin(5 * a + .8)

    # Profile from the edge of the brim to the middle of the crown:
    # (outwards from the head line in metres, or share of it; height)
    def point(kind, a, under=0.0):
        sx, cz = math.sin(a), math.cos(a)
        if kind[0] == 'brim':
            t = kind[1]
            x, z, y = (half_x + .066 * t) * sx, (half_z + .066 * t) * cz, brim(t, a) + .004 - under
        else:
            share, height = kind[1:]
            x, z = half_x * share * sx, half_z * share * cz
            # Crease along the top and a pinch on either side in front.
            crease = .020 * max(0, 1 - abs(x) / .035) ** 2 * (height > .7) * (1 - .5 * abs(z) / half_z)
            pinch = .012 * math.exp(-((abs(a if a < math.pi else a - 2 * math.pi) - .62) / .30) ** 2) * min(1, max(0, height - .45) / .3)
            x, z, y = x * (1 - pinch / half_x), z * (1 - pinch / half_z), crown * height - crease
        y, z = y * math.cos(tilt) - z * math.sin(tilt), y * math.sin(tilt) + z * math.cos(tilt)
        return np.array([middle[0] + x, line + y, middle[2] + z])

    sides = [('crown', 1.0, .05), ('crown', 1.0, .25), ('crown', .985, .45), ('crown', .955, .65), ('crown', .90, .82),
             ('crown', .82, .93), ('crown', .70, .99), ('crown', .54, 1.01), ('crown', .36, 1.01), ('crown', .18, 1.01), ('crown', .004, 1.01)]
    shares = [1, .985, .85, .7, .5, .3, .12, 0]
    sheets = [
        ([[point(('brim', t), 2 * math.pi * k / around) for k in range(around + 1)] for t in shares]
         + [[point(kind, 2 * math.pi * k / around) for k in range(around + 1)] for kind in sides], 'cloth'),
        ([[point(('brim', t), 2 * math.pi * k / around, .0035) for k in range(around + 1)] for t in reversed(shares)], 'cloth'),
        ([[point(('brim', 1), 2 * math.pi * k / around, .0035 * (1 - i)) for k in range(around + 1)] for i in range(2)], 'cloth')]
    band = []
    for bulge, height in ((1.0, .03), (1.022, .06), (1.026, .16), (1.022, .27), (1.0, .30)):
        band.append([point(('crown', bulge, height), 2 * math.pi * k / around) for k in range(around + 1)])
    sheets.append((band, 'band'))
    # Smooth pieces of the body photo (left, top, width, height), used as
    # mirrored tiles so that no seam shows; metres per texture width.
    patch = {'cloth': (.170, .115, .075, .085), 'band': (.420, .870, .160, .040)}
    metres = 2.0
    rows, triangles = [], []
    slots = [(SLOT['Bip01 Head'], 1.0)] + [(0, 0.0)] * 3
    for sheet, look in sheets:
        grid = np.array(sheet)
        n_rows, n_columns = grid.shape[:2]
        along = np.concatenate([grid[:, -2:-1], grid, grid[:, 1:2]], axis=1)
        d_a = along[:, 2:] - along[:, :-2]
        d_r = np.gradient(grid, axis=0)
        normals = np.cross(d_r, d_a)
        normals /= np.maximum(np.linalg.norm(normals, axis=2, keepdims=True), 1e-9)
        if sheet is sheets[0][0]:
            normals[-1] = [0, 1, 0]
        length = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(grid, axis=0), axis=2).mean(axis=1))])
        base = len(rows)
        left, high, wide, tall = patch[look]
        for i in range(n_rows):
            for k in range(n_columns):
                def tile(x, size):
                    x = (x / metres / size) % 2
                    return size * (x if x < 1 else 2 - x)
                # Along the rim and across it, so the weave keeps its size.
                u = left + tile(k / around * 2 * math.pi * (half_x + half_z) / 2, wide)
                v = high + tile(length[i], tall)
                rows.append((grid[i, k], tuple(normals[i, k]), (u, v), slots))
        for i in range(n_rows - 1):
            for k in range(n_columns - 1):
                q = base + i * n_columns + k
                triangles += [q, q + 1, q + n_columns, q + 1, q + n_columns + 1, q + n_columns]
    return rows, triangles


# The hat hides the crown, so the loose strips of hair on it go.
primitives = [p for p in primitives if p[0] != 'opacity']
hat_rows, hat_triangles = bush_hat()
for name, rows, triangles in primitives:
    if name == 'body':
        triangles += [len(rows) + i for i in hat_triangles]
        rows += hat_rows
floor = min(r[0][1] for _, rows, _ in primitives for r in rows)
top = max(r[0][1] for _, rows, _ in primitives for r in rows)
print('MAN', {n: len(t) // 3 for n, _, t in primitives}, 'floor', round(floor, 4), 'top', round(top, 4), 'joints', len(BONES))


# --- Motion capture ----------------------------------------------------------------------------
def record(path):
    """Turn of every bone and place of the pelvis per frame, fitted to his legs."""
    actor = load(MOTIONS / path)
    scene = bpy.context.scene
    last = int(bpy.data.actions[0].frame_range[1])
    turns, places, hips = [], [], []
    for frame in range(1, last + 1):
        scene.frame_set(frame)
        poses = {n: actor.matrix_world @ actor.pose.bones[n].matrix for n in BONES}
        turns.append({n: axes(m) for n, m in poses.items()})
        places.append(AXES @ np.array(poses['Bip01 Pelvis'].translation))
    def leg(get):
        return sum(np.linalg.norm(get(a) - get(b)) for a, b in
                   (('Bip01 R Thigh', 'Bip01 R Calf'), ('Bip01 R Calf', 'Bip01 R Foot')))
    his = leg(lambda n: rest_at[n])
    scene.frame_set(1)
    theirs = leg(lambda n: AXES @ np.array((actor.matrix_world @ actor.pose.bones[n].matrix).translation))
    scale = his / theirs
    return turns, [p * scale for p in places], scale


def pose_joints(turns, place):
    """Place of every joint for one frame."""
    at = {}
    for name in BONES:
        parent = PARENT[name]
        if parent is None:
            at[name] = np.array(place)
        else:
            offset = rest_turn[parent].T @ (rest_at[name] - rest_at[parent])
            at[name] = at[parent] + turns[parent] @ offset
    return at


# Points below the soles, fixed to foot and toe bones.
def soles():
    points = {}
    for side in 'RL':
        for bone in (f'Bip01 {side} Foot', f'Bip01 {side} Toe0'):
            low = [r[0] for _, rows, _ in primitives for r in rows
                   if any(s == SLOT[bone] and w > .5 for s, w in r[3]) and r[0][1] < floor + .02]
            points[bone] = [rest_turn[bone].T @ (np.array(p) - rest_at[bone]) for p in low]
    return points


SOLES = soles()


def lowest(turns, place, side=None):
    at = pose_joints(turns, place)
    return min((at[b] + turns[b] @ p)[1] for b, points in SOLES.items() if side is None or f' {side} ' in b for p in points)


def quaternion(matrix):
    q = Matrix(matrix.tolist()).to_quaternion()
    return np.array([q.x, q.y, q.z, q.w])


def local(turns):
    return {n: quaternion(turns[n] if PARENT[n] is None else turns[PARENT[n]].T @ turns[n]) for n in BONES}


def close(frames):
    """Spreads what is missing between the last and the first frame over the loop."""
    n = len(frames) - 1
    first, last = frames[0], frames[-1]
    out = []
    for i, (turn, place) in enumerate(frames):
        share = i / n - .5
        fixed = {}
        for name, q in turn.items():
            a = first[0][name]
            b = last[0][name] * (1 if np.dot(a, last[0][name]) >= 0 else -1)
            q = q * (1 if np.dot(a, q) >= 0 else -1)
            fixed[name] = q - (b - a) * share
            fixed[name] /= np.linalg.norm(fixed[name])
        out.append((fixed, place - (last[1] - first[1]) * share))
    out[-1] = out[0]
    return out


def gait(path):
    turns, places, scale = record(path)
    n = len(turns) - 1
    stride = places[-1][2] - places[0][2]
    middle = np.mean([p[0] for p in places[:-1]])
    # The right heel lands where its sole first comes down in front of him.
    heights = [lowest(t, p, 'R') for t, p in zip(turns[:-1], places[:-1])]
    ground = min(heights + [lowest(t, p, 'L') for t, p in zip(turns, places)])
    front = [(pose_joints(t, p)['Bip01 R Foot'] - p)[2] for t, p in zip(turns[:-1], places[:-1])]
    landing = next(i for i in range(n) if heights[i] < ground + .025 and heights[i - 1] >= ground + .025 and front[i] > 0)
    frames = []
    for k in range(n + 1):
        i = landing + k
        lap, i = divmod(i, n)
        place = places[i].copy()
        place -= [middle, ground, places[landing][2] + stride * (k / n - lap)]
        frames.append((local(turns[i]), place))
    # Sway about the middle rather than about the landing.
    shift = np.mean([f[1][2] for f in frames[:-1]])
    frames = [(q, p - [0, 0, shift]) for q, p in frames]
    print('GAIT', path.split('/')[-1], 'stride', round(stride, 3), 'speed', round(stride / n * FPS, 2), 'legs', round(scale, 3),
          'landing', landing, 'of', n)
    return close(frames), n / FPS, turns, landing


walk, walk_time, _, _ = gait(WALK)
run, run_time, run_turns, run_landing = gait(RUN)

idle_turns, idle_places, _ = record(IDLE)
gap = max(np.degrees(np.arccos(np.clip((np.trace(idle_turns[0][n].T @ idle_turns[-1][n]) - 1) / 2, -1, 1))) for n in BONES)
print('IDLE', len(idle_turns), 'frames, ends apart by', round(gap, 2), 'degrees')
# Feet flat on the ground, him upright over the origin.
ground = np.median([lowest(t, p) for t, p in zip(idle_turns[::10], idle_places[::10])])
feet = [pose_joints(t, p) for t, p in zip(idle_turns[::10], idle_places[::10])]
centre = np.mean([(f['Bip01 R Foot'] + f['Bip01 L Foot']) / 2 for f in feet], axis=0)
STEP = 3
picked = list(range(0, len(idle_turns) - 1, STEP)) + [len(idle_turns) - 1]
idle = close([(local(idle_turns[i]), idle_places[i] - [centre[0], ground, centre[2]]) for i in picked])
idle_time = (len(idle_turns) - 1) / FPS

# The library has no jump: the flight between two steps of the run, eased
# towards standing, drifting a little so that it is alive.
flight = max(range(len(run) - 1), key=lambda k: lowest(run_turns[(run_landing + k) % (len(run) - 1)], run[k][1]))


def ease(a, b, share):
    out = {}
    for n in a:
        q = b[n] * (1 if np.dot(a[n], b[n]) >= 0 else -1)
        out[n] = a[n] * (1 - share) + q * share
        out[n] /= np.linalg.norm(out[n])
    return out


air = []
for k in range(9):
    drift = .5 - .5 * math.cos(2 * math.pi * k / 8)
    turn = ease(run[flight][0], idle[0][0], .38 + .08 * drift)
    air.append((turn, run[flight][1] * [0, 1, 0] + [0, .01, 0]))
CLIPS = [('idle', idle, idle_time), ('walk', walk, walk_time), ('run', run, run_time), ('air', air, 1.2)]


# --- Textures ----------------------------------------------------------------------------------
def picture(name, size):
    image = bpy.data.images.load(str(AVATAR / f'Textures/{PREFIX}_{name}.tga'))
    image.colorspace_settings.name = 'Non-Color'
    if image.size[0] != size:
        image.scale(size, size)
    pixels = np.empty(size * size * 4, np.float32)
    image.pixels.foreach_get(pixels)
    return pixels.reshape(size, size, 4)[::-1]  # top row first


def encoded(pixels, kind, quality=90):
    height, width = pixels.shape[:2]
    image = bpy.data.images.new('out', width, height, alpha=kind == 'PNG')
    image.colorspace_settings.name = 'Non-Color'
    image.pixels.foreach_set(pixels[::-1].astype(np.float32).ravel())
    scene = bpy.context.scene
    settings = scene.render.image_settings
    settings.file_format, settings.color_mode = kind, 'RGBA' if kind == 'PNG' else 'RGB'
    settings.quality, settings.compression = quality, 100
    scene.view_settings.view_transform = 'Raw' if 'Raw' in [v.identifier for v in type(scene.view_settings).bl_rna.properties['view_transform'].enum_items] else 'Standard'
    with tempfile.TemporaryDirectory() as folder:
        path = str(Path(folder) / 'out')
        image.filepath_raw, image.file_format = path, kind
        image.save(quality=quality) if kind == 'JPEG' else image.save()
        return Path(path).read_bytes()


def soft(x, a, b):
    t = np.clip((x - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


def region(size, x0, y0, x1, y1):
    mask = np.zeros((size, size), np.float32)
    mask[int(y0 * size):int(y1 * size), int(x0 * size):int(x1 * size)] = 1
    return mask


def surface(part, size=1024):
    """glTF roughness (G) from the specular photo; alpha: share of skin."""
    colour = picture(f'{part}_color', size)[..., :3]
    shine = picture(f'{part}_specular', size)[..., :3].max(axis=2)
    out = np.zeros((size, size, 4), np.float32)
    out[..., 1] = np.clip(.90 - 1.9 * shine, .16, .92)
    r, g, b = colour[..., 0], colour[..., 1], colour[..., 2]
    fleshy = soft(r - b, .14, .26) * soft(r, .42, .62)
    if part == 'head':
        fleshy *= region(size, 0, 0, 1, .60) * (1 - soft(shine, .5, .6))
    else:
        fleshy = np.maximum(region(size, 0, .83, .24, 1), region(size, .77, .83, 1, 1)) * soft(r, .2, .4)
    out[..., 3] = fleshy
    # Alpha must not vanish entirely, or image tools drop the colour below it.
    out[..., 3] = np.clip(out[..., 3], 1 / 255, 1)
    return out


# --- GLB ---------------------------------------------------------------------------------------
binary = bytearray()
views, accessors, images, textures = [], [], [], []


def view(data, target=None):
    binary.extend(b'\0' * (-len(binary) % 4))
    entry = {'buffer': 0, 'byteOffset': len(binary), 'byteLength': len(data)}
    if target:
        entry['target'] = target
    binary.extend(data)
    views.append(entry)
    return len(views) - 1


def accessor(values, kind, component, target=None, limits=False):
    dtype = {5126: '<f4', 5121: 'u1', 5123: '<u2'}[component]
    array = np.asarray(values, dtype=dtype)
    entry = {'bufferView': view(array.tobytes(), target), 'componentType': component, 'count': len(array), 'type': kind}
    if limits:
        flat = array.reshape(len(array), -1)
        entry['min'], entry['max'] = flat.min(axis=0).tolist(), flat.max(axis=0).tolist()
    accessors.append(entry)
    return len(accessors) - 1


def texture(name, data, kind):
    images.append({'name': name, 'mimeType': f'image/{kind.lower()}', 'bufferView': view(data)})
    textures.append({'source': len(images) - 1, 'sampler': 0})
    return {'index': len(textures) - 1}


materials = []
for part, _, _ in primitives:
    materials.append({'name': part, 'extras': {'skinInRoughnessAlpha': True}, 'pbrMetallicRoughness': {
        'metallicFactor': 0, 'roughnessFactor': 1,
        'baseColorTexture': texture(part, encoded(picture(f'{part}_color', 2048), 'JPEG', 90), 'JPEG'),
        'metallicRoughnessTexture': texture(f'{part} roughness', encoded(surface(part), 'PNG'), 'PNG')},
        'normalTexture': texture(f'{part} relief', encoded(picture(f'{part}_normal', 1024), 'JPEG', 95), 'JPEG')})

parts = []
for index, (_, rows, triangles) in enumerate(primitives):
    parts.append({'material': index, 'mode': 4, 'attributes': {
        'POSITION': accessor([r[0] - [0, floor, 0] for r in rows], 'VEC3', 5126, 34962, True),
        'NORMAL': accessor([r[1] for r in rows], 'VEC3', 5126, 34962),
        'TEXCOORD_0': accessor([r[2] for r in rows], 'VEC2', 5126, 34962),
        'JOINTS_0': accessor([[s for s, _ in r[3]] for r in rows], 'VEC4', 5121, 34962),
        'WEIGHTS_0': accessor([[w for _, w in r[3]] for r in rows], 'VEC4', 5126, 34962)},
        'indices': accessor(triangles, 'SCALAR', 5123, 34963)})

nodes = [{'name': 'explorer', 'mesh': 0, 'skin': 0}]
for name in BONES:
    parent = PARENT[name]
    base = rest_turn[parent] if parent else np.eye(3)
    offset = base.T @ (rest_at[name] - (rest_at[parent] if parent else np.array([0, floor, 0])))
    nodes.append({'name': our_name(name), 'translation': offset.tolist(), 'rotation': quaternion(base.T @ rest_turn[name]).tolist()})
    if parent:
        nodes[1 + SLOT[parent]].setdefault('children', []).append(len(nodes) - 1)
inverse = []
for name in BONES:
    m = np.eye(4)
    m[:3, :3] = rest_turn[name].T
    m[:3, 3] = -rest_turn[name].T @ (rest_at[name] - [0, floor, 0])
    inverse.append(m.T.ravel())  # columns

animations = []
for title, frames, duration in CLIPS:
    times = accessor([[duration * i / (len(frames) - 1)] for i in range(len(frames))], 'SCALAR', 5126, None, True)
    samplers, channels = [], []
    for name in BONES:
        keys = [frames[0][0][name]]
        for q, _ in frames[1:]:
            keys.append(q[name] * (1 if np.dot(keys[-1], q[name]) >= 0 else -1))
        samplers.append({'input': times, 'output': accessor(keys, 'VEC4', 5126), 'interpolation': 'LINEAR'})
        channels.append({'sampler': len(samplers) - 1, 'target': {'node': 1 + SLOT[name], 'path': 'rotation'}})
    samplers.append({'input': times, 'output': accessor([p for _, p in frames], 'VEC3', 5126), 'interpolation': 'LINEAR'})
    channels.append({'sampler': len(samplers) - 1, 'target': {'node': 1, 'path': 'translation'}})
    animations.append({'name': title, 'samplers': samplers, 'channels': channels})

document = {
    'asset': {'version': '2.0', 'generator': 'AOWIS build_explorer.py',
              'copyright': 'Avatar and motion capture (c) 2020 Microsoft, Rocketbox Avatar Library, MIT License'},
    'scene': 0, 'scenes': [{'nodes': [0, 1]}], 'nodes': nodes,
    'meshes': [{'name': 'explorer', 'primitives': parts}],
    'skins': [{'joints': list(range(1, len(BONES) + 1)), 'inverseBindMatrices': accessor(inverse, 'MAT4', 5126), 'skeleton': 1}],
    'materials': materials, 'textures': textures, 'images': images,
    'samplers': [{'magFilter': 9729, 'minFilter': 9987}], 'animations': animations}
binary.extend(b'\0' * (-len(binary) % 4))
document['accessors'], document['bufferViews'], document['buffers'] = accessors, views, [{'byteLength': len(binary)}]
text = json.dumps(document, separators=(',', ':')).encode()
text += b' ' * (-len(text) % 4)
total = 12 + 8 + len(text) + 8 + len(binary)
Path(args.output).write_bytes(struct.pack('<4sII', b'glTF', 2, total) + struct.pack('<I4s', len(text), b'JSON') + text
                              + struct.pack('<I4s', len(binary), b'BIN\0') + bytes(binary))
print('EXPORTED', args.output, round(total / 1e6, 2), 'MB', {i['name']: views[i['bufferView']]['byteLength'] // 1024 for i in images})
