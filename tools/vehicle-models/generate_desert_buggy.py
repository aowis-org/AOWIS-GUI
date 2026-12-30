#!/usr/bin/env python3
"""Original unarmed AOWIS desert buggy. Blender 4.0 or newer, no
external assets. Its proportions follow photos of the Chenowth Desert
Patrol Vehicle (see desert_buggy.md); every part is our own design.

All positions here are (right, forward, up) in metres, origin on the ground
halfway between the axles. glTF gets +X right, +Y up, +Z forward.

Ambient occlusion and dust are baked per vertex and looked up in one small
colour ramp per material (u = openness, v = dust). That needs no large
textures and stays sharp at any distance.

Run: blender -b -t 8 -P generate_desert_buggy.py -- --output-dir output
"""
import argparse
import json
import random
import sys
from math import atan2, cos, pi, radians, sin, sqrt
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
import desert_buggy_layout as layout

parser = argparse.ArgumentParser()
parser.add_argument('--output-dir', default='output')
parser.add_argument('--no-render', action='store_true')
parser.add_argument('--samples', type=int, default=48)
parser.add_argument('--view', choices=['all', 'front', 'rear', 'side', 'cabin', 'preview'], default='all')
parser.add_argument('--driver', help='also show this driver GLB in the renders')
parser.add_argument('--occlusion-rays', type=int, default=40)
args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])
OUT = Path(args.output_dir).resolve()
OUT.mkdir(parents=True, exist_ok=True)
random.seed(7)

bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)
for old in list(bpy.data.materials):
    bpy.data.materials.remove(old)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'


def V(x, f, u):
    return Vector((x, -f, u))


# --- Materials -------------------------------------------------------------
# name: linear base colour, roughness, metallic, dust pick-up, emission
MATERIALS = {
    'Desert sand paint': ((.46, .325, .175), .50, .05, .45, 0),
    'Sand paint, shaded trim': ((.27, .20, .115), .55, .05, .45, 0),
    'Frame, dark olive powder coat': ((.062, .070, .045), .45, .25, .38, 0),
    'Black polymer': ((.024, .026, .026), .60, .0, .40, 0),
    'Tyre rubber': ((.018, .018, .017), .80, .0, .27, 0),
    'Wheel alloy': ((.21, .215, .205), .38, .75, .40, 0),
    'Machined steel': ((.36, .37, .365), .28, .9, .25, 0),
    'Cast alloy': ((.17, .175, .17), .50, .6, .45, 0),
    'Raw aluminium': ((.29, .295, .285), .40, .8, .40, 0),
    'Spring, signal orange': ((.62, .17, .035), .40, .1, .35, 0),
    'Seat fabric, charcoal': ((.040, .044, .044), .90, .0, .30, 0),
    'Seat insert, grey': ((.105, .112, .100), .90, .0, .30, 0),
    'Webbing, olive': ((.17, .175, .10), .85, .0, .45, 0),
    'Canvas, tan': ((.34, .27, .17), .92, .0, .45, 0),
    'Canvas, field green': ((.13, .15, .085), .92, .0, .45, 0),
    'Jerrycan olive': ((.075, .100, .040), .55, .1, .38, 0),
    'Exhaust, heat stained': ((.30, .225, .16), .45, .8, .30, 0),
    'Lamp glass': ((.80, .86, .88), .12, .0, .12, .25),
    'Tail lamp red': ((.50, .018, .012), .25, .0, .15, .25),
    'Indicator amber': ((.80, .27, .03), .25, .0, .15, .20),
    'Instrument face': ((.025, .032, .034), .35, .0, .0, .0),
    'Instrument marking': ((.80, .82, .78), .5, .0, .0, .3),
    'Fire red': ((.52, .035, .022), .40, .0, .30, 0),
    'Fan shroud black': ((.035, .036, .036), .40, .2, .35, 0),
}
DUST = (.43, .315, .185)


def srgb(value):
    value = min(1.0, max(0.0, value))
    return 12.92 * value if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055


RAMP_WIDTH, RAMP_HEIGHT = 64, 32


def make_material(name):
    colour, roughness, metallic, dust, emission = MATERIALS[name]
    image = bpy.data.images.new(name, RAMP_WIDTH, RAMP_HEIGHT)
    pixels = []
    for row in range(RAMP_HEIGHT):
        dusty = dust * row / (RAMP_HEIGHT - 1)
        for column in range(RAMP_WIDTH):
            openness = column / (RAMP_WIDTH - 1)
            # Occluded places also get a little of the warm bounce light.
            shade = .16 + .84 * openness ** 1.25
            for channel in range(3):
                base = colour[channel] + (DUST[channel] * .85 - colour[channel]) * dusty
                bounce = (1 - openness) * .010 * (1.3, 1.0, .7)[channel]
                pixels.append(srgb(base * shade + bounce))
            pixels.append(1.0)
    image.pixels = pixels
    image.pack()
    material = bpy.data.materials.new(name)
    material.use_nodes = True
    material.diffuse_color = (*colour, 1)
    tree = material.node_tree
    shader = tree.nodes.get('Principled BSDF')
    texture = tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    texture.interpolation = 'Linear'
    tree.links.new(texture.outputs['Color'], shader.inputs['Base Color'])
    shader.inputs['Roughness'].default_value = roughness
    shader.inputs['Metallic'].default_value = metallic
    if emission:
        shader.inputs['Emission Color'].default_value = (*colour, 1)
        shader.inputs['Emission Strength'].default_value = emission
    return material


SAND, TRIM, FRAME, BLACK, RUBBER, RIM, STEEL, CAST, ALUM, COIL, FABRIC, INSERT, BELT, TAN, GREEN, CAN, \
    EXHAUST, GLASS, RED, AMBER, DIAL, MARK, FIRE, SHROUD = MATERIALS

# --- Geometry collection -----------------------------------------------------
# Everything is appended to one bmesh per (moving group, material).
CHASSIS = 'chassis'
parts = {}
origin = Vector()


def assembly_at(forward, up):
    """What follows is built in coordinates of an assembly placed here."""
    global origin
    origin = V(0, forward, up)


# Suspension parts that follow a wheel: name -> (fixed point, following point).
# The app lifts each point of a part by a share of the wheel's travel: none at
# the fixed point, all of it at the following point, in proportion between and
# beyond. Without a following point the whole part moves with the wheel.
suspension = {}
current_part = CHASSIS


def part(name, fixed=None, following=None):
    """What follows belongs to this suspension part; without a name to the chassis."""
    global current_part
    current_part = name or CHASSIS
    if name:
        suspension[name] = (Vector(fixed), Vector(following) if following is not None else None)


def target(material, group):
    group = current_part if group == CHASSIS else group
    return parts.setdefault((group, material), bmesh.new())


def emit(points, faces, material, group=CHASSIS):
    mesh = target(material, group)
    vertices = [mesh.verts.new(Vector(p) + origin) for p in points]
    for face in faces:
        try:
            mesh.faces.new([vertices[i] for i in face])
        except ValueError:
            pass


def emit_bmesh(source, material, group=CHASSIS, matrix=None):
    source.verts.index_update()
    points = [matrix @ v.co if matrix else v.co.copy() for v in source.verts]
    emit(points, [[v.index for v in f.verts] for f in source.faces], material, group)
    source.free()


def frame_of(direction, hint=None):
    d = Vector(direction).normalized()
    side = Vector(hint) if hint is not None else (Vector((0, 0, 1)) if abs(d.z) < .92 else Vector((0, 1, 0)))
    u = d.cross(side).normalized()
    return d, u, d.cross(u)


def box(centre, size, material, bevel=.006, rotation=None, group=CHASSIS, segments=2):
    """Rounded box; size is (right, forward, up)."""
    mesh = bmesh.new()
    bmesh.ops.create_cube(mesh, size=1)
    for v in mesh.verts:
        v.co = Vector((v.co.x * size[0], v.co.y * size[1], v.co.z * size[2]))
    bevel = min(bevel, min(size) * .45)
    if bevel > 0:
        bmesh.ops.bevel(mesh, geom=list(mesh.edges), offset=bevel, segments=segments, affect='EDGES', profile=.5)
    matrix = Matrix.Translation(centre) @ (rotation.to_4x4() if rotation else Matrix.Identity(4))
    emit_bmesh(mesh, material, group, matrix)


def tilt(degrees):
    """Leans the top backwards."""
    return Matrix.Rotation(radians(-degrees), 3, 'X')


def loft(rings, material, group=CHASSIS, caps=True, closed=False):
    n = len(rings[0])
    points = [p for ring in rings for p in ring]
    faces = []
    count = len(rings)
    for i in range(count if closed else count - 1):
        k = (i + 1) % count
        for j in range(n):
            faces.append((i * n + j, i * n + (j + 1) % n, k * n + (j + 1) % n, k * n + j))
    if caps and not closed:
        faces.append(tuple(range(n - 1, -1, -1)))
        faces.append(tuple((count - 1) * n + j for j in range(n)))
    emit(points, faces, material, group)


def sweep(points, radius, material, group=CHASSIS, sides=14, closed=False, caps=True, flat=1.0, hint=None):
    """Tube along a path. radius may be a function of 0..1. flat squeezes it."""
    path = [Vector(p) for p in points]
    rings, u = [], None
    for i, p in enumerate(path):
        before = path[i - 1] if i > 0 or closed else p
        after = path[(i + 1) % len(path)] if i + 1 < len(path) or closed else p
        d = (after - before).normalized()
        if u is None:
            _, u, _ = frame_of(d, hint)
        else:
            u = (u - d * u.dot(d)).normalized()
        w = d.cross(u)
        r = radius(i / max(1, len(path) - 1)) if callable(radius) else radius
        rings.append([p + r * (cos(2 * pi * j / sides) * u + flat * sin(2 * pi * j / sides) * w) for j in range(sides)])
    loft(rings, material, group, caps, closed)


def bend(points, corner=.07, step=.10):
    """Round the corners of a path (arc of about `corner`) and subdivide it."""
    a = [Vector(p) for p in points]
    out = [a[0]]
    for i in range(1, len(a) - 1):
        before, here, after = a[i - 1], a[i], a[i + 1]
        cut = min(corner, (here - before).length * .48, (after - here).length * .48)
        start = here + (before - here).normalized() * cut
        end = here + (after - here).normalized() * cut
        for k in range(7):
            t = k / 6
            out.append((1 - t) ** 2 * start + 2 * t * (1 - t) * here + t * t * end)
    out.append(a[-1])
    dense = [out[0]]
    for p in out[1:]:
        pieces = max(1, int((p - dense[-1]).length / step))
        origin = dense[-1]
        dense.extend(origin.lerp(p, k / pieces) for k in range(1, pieces + 1))
    return dense


def pipe(points, radius=.020, material=FRAME, corner=.09, group=CHASSIS, sides=14):
    sweep(bend(points, corner), radius, material, group, sides)


def weld(p, radius, material=FRAME, group=CHASSIS):
    """Fillet where tubes meet, so no raw intersection line shows."""
    mesh = bmesh.new()
    bmesh.ops.create_icosphere(mesh, subdivisions=2, radius=radius * 1.22)
    emit_bmesh(mesh, material, group, Matrix.Translation(p))


def rod(a, b, radius, material, group=CHASSIS, sides=16, radius2=None, step=.12):
    a, b = Vector(a), Vector(b)
    pieces = max(1, int((b - a).length / step))
    r2 = radius if radius2 is None else radius2
    sweep([a.lerp(b, k / pieces) for k in range(pieces + 1)], lambda t: radius + (r2 - radius) * t,
          material, group, sides)


def lathe(origin, axis, profile, material, group=CHASSIS, sides=32, closed=False, hint=None):
    """profile: (distance along axis, radius)."""
    origin = Vector(origin)
    d, u, w = frame_of(axis, hint)
    rings = [[origin + d * along + r * (cos(2 * pi * j / sides) * u + sin(2 * pi * j / sides) * w)
              for j in range(sides)] for along, r in profile]
    loft(rings, material, group, caps=not closed, closed=closed)


def bolt(p, axis, radius=.008, group=CHASSIS, material=STEEL):
    lathe(p, axis, [(0, radius * 1.5), (radius * .35, radius * 1.45)], material, group, 12)
    lathe(Vector(p) + Vector(axis).normalized() * radius * .35, axis, [(0, radius), (radius * .8, radius * .96)],
          material, group, 6)


def panel(corners, material, thickness=.006, bevel=.0, crown=.0, cuts=8, group=CHASSIS):
    """Formed sheet between four corners (near left/right, far right/left),
    with a rolled hem all round. crown bulges it outwards."""
    a, b, c, d = [Vector(p) for p in corners]
    normal = (c - a).cross(d - b).normalized()
    front, back = [], []
    for i in range(cuts + 1):
        for j in range(cuts + 1):
            s, t = i / cuts, j / cuts
            p = a.lerp(b, s).lerp(d.lerp(c, s), t)
            bulge = crown * (1 - (2 * s - 1) ** 2) * (1 - .6 * (2 * t - 1) ** 2)
            hem = -.004 if i in (0, cuts) or j in (0, cuts) else 0
            front.append(p + normal * (bulge + hem))
            back.append(p + normal * (bulge - thickness))
    n = cuts + 1
    offset = len(front)
    faces = []
    for i in range(cuts):
        for j in range(cuts):
            q = (i * n + j, (i + 1) * n + j, (i + 1) * n + j + 1, i * n + j + 1)
            faces.append(q)
            faces.append(tuple(offset + k for k in reversed(q)))
    rim = [i * n for i in range(n)] + [cuts * n + j for j in range(1, n)] + \
          [i * n + cuts for i in range(cuts - 1, -1, -1)] + [j for j in range(cuts - 1, 0, -1)]
    for k in range(len(rim)):
        p, q = rim[k], rim[(k + 1) % len(rim)]
        faces.append((q, p, offset + p, offset + q))
    emit(front + back, faces, material, group)


def pillow(centre, size, material, rotation=None, group=CHASSIS, power=4.0, cuts=12, groove=None):
    """Upholstery: a superellipsoid; groove(x, f) presses seams into the top."""
    mesh = bmesh.new()
    bmesh.ops.create_cube(mesh, size=2)
    bmesh.ops.subdivide_edges(mesh, edges=list(mesh.edges), cuts=cuts, use_grid_fill=True)
    for v in mesh.verts:
        p = v.co.copy()
        norm = (abs(p.x) ** power + abs(p.y) ** power + abs(p.z) ** power) ** (1 / power)
        p /= norm
        if groove and p.z > 0:
            p.z -= groove(p.x, p.y) / size[2] * 2
        v.co = Vector((p.x * size[0] / 2, p.y * size[1] / 2, p.z * size[2] / 2))
    matrix = Matrix.Translation(centre) @ (rotation.to_4x4() if rotation else Matrix.Identity(4))
    emit_bmesh(mesh, material, group, matrix)


def strap(points, width, material=BELT, thickness=.004, side=(1, 0, 0), group=CHASSIS):
    path = bend(points, .03, .04)
    rings = []
    side = Vector(side)
    for i, p in enumerate(path):
        d = (path[min(i + 1, len(path) - 1)] - path[max(i - 1, 0)]).normalized()
        s = (side - d * side.dot(d)).normalized()
        n = d.cross(s)
        rings.append([p - s * width / 2 - n * thickness / 2, p + s * width / 2 - n * thickness / 2,
                      p + s * width / 2 + n * thickness / 2, p - s * width / 2 + n * thickness / 2])
    loft(rings, material, group)


def mirrored(function):
    for side in (-1, 1):
        function(side)


# --- Space frame ---------------------------------------------------------------
R = .0225  # main tubes, 45 mm
r = .016   # bracing, 32 mm
HOOP_F = layout.COCKPIT_F - .50
TAIL_F = -(layout.HALF_WHEELBASE - 1.36)      # engine and rear arms were laid out around an axle at -1.36


def bonnet(f):
    """Half width and height of the bonnet's edge."""
    t = (f - .44) / 1.26
    return .575 - .165 * t, .935 - .255 * t


def frame_side(s):
    pipe([V(s * .355, 1.70, .47), V(s * .45, 1.05, .385), V(s * .61, .55, .335), V(s * .63, HOOP_F - .03, .335),
          V(s * .46, -1.16, .43), V(s * .40, -1.68, .50)], R)
    # Main hoop, windscreen hoop and the low, short roof between them.
    pipe([V(s * .63, HOOP_F, .335), V(s * .645, HOOP_F, 1.08), V(s * .52, HOOP_F, 1.465), V(0, HOOP_F, 1.485)], R, corner=.14)
    pipe([V(s * .60, .52, .335), V(s * .60, .50, .915), V(s * .515, .14, 1.425), V(0, .12, 1.440)], R, corner=.09)
    pipe([V(s * .515, .14, 1.425), V(s * .52, -.25, 1.462), V(s * .52, HOOP_F, 1.465)], R)
    pipe([V(s * .52, HOOP_F, 1.465), V(s * .50, -1.10, 1.300), V(s * .44, -1.78, 1.02), V(s * .40, -2.04, .74),
          V(s * .38, -2.01, .52)], R, corner=.12)
    # Top edge of the tub.
    pipe([V(s * .645, HOOP_F, .925), V(s * .652, -.56, .735), V(s * .652, .25, .735), V(s * .605, .50, .90)], R, corner=.10)
    rod(V(s * .63, -.15, .335), V(s * .652, -.15, .735), r, FRAME)
    # Nose: long upper rails down to the front suspension bulkheads.
    pipe([V(s * .60, .50, .90), V(s * .465, 1.10, .777), V(s * .385, 1.68, .658), V(s * .375, 1.70, .47)], R, corner=.06)
    for a, b in [((.45, 1.05, .385), (.60, .50, .88)), ((.45, 1.05, .385), (.465, 1.10, .77)),
                 ((.40, 1.42, .43), (.465, 1.10, .77)), ((.40, 1.42, .43), (.385, 1.68, .645))]:
        rod(V(s * a[0], a[1], a[2]), V(s * b[0], b[1], b[2]), r, FRAME)
    # Engine bay triangulation.
    for a, b in [((.63, HOOP_F, .38), (.50, -1.10, 1.28)), ((.46, -1.16, .43), (.50, -1.10, 1.30)),
                 ((.46, -1.16, .43), (.44, -1.78, 1.02)), ((.40, -1.68, .50), (.44, -1.78, 1.02)),
                 ((.645, HOOP_F, .925), (.50, -1.10, 1.29))]:
        rod(V(s * a[0], a[1], a[2]), V(s * b[0], b[1], b[2]), r, FRAME)
    for p, size in [((.52, HOOP_F, 1.465), R), ((.515, .14, 1.425), R), ((.645, HOOP_F, .925), R), ((.60, .50, .90), R),
                    ((.50, -1.10, 1.30), R), ((.44, -1.78, 1.02), R), ((.46, -1.16, .43), R), ((.45, 1.05, .385), R),
                    ((.465, 1.10, .777), R), ((.63, HOOP_F, .335), R), ((.60, .52, .335), R), ((.652, -.15, .735), r),
                    ((.63, -.15, .335), r), ((.40, 1.42, .43), r), ((.40, -1.68, .50), R)]:
        weld(V(s * p[0], p[1], p[2]), size)


mirrored(frame_side)
for f, u, w, size in [(1.70, .47, .375, R), (1.68, .658, .385, R), (1.10, .777, .465, R), (1.05, .385, .45, r), (.50, .905, .60, R),
                      (.52, .335, .60, R), (HOOP_F, .335, .63, R), (HOOP_F, .925, .64, R), (-1.16, .43, .46, r),
                      (-1.10, 1.30, .50, R), (-1.78, 1.02, .44, R), (-2.03, .74, .40, R), (-.15, .335, .63, r)]:
    rod(V(-w, f, u), V(w, f, u), size, FRAME)
rod(V(-.63, HOOP_F, 1.10), V(.62, HOOP_F, .925), r, FRAME)     # hoop diagonal
for x in (-.17, .17):
    rod(V(x, .12, 1.438), V(x, HOOP_F, 1.482), r, FRAME)        # open roof, two bars over the heads
    weld(V(x, .12, 1.438), r)
    weld(V(x, HOOP_F, 1.482), r)
rod(V(-.50, -1.10, 1.30), V(.51, HOOP_F, 1.46), r, FRAME)
rod(V(.50, -1.10, 1.30), V(-.51, HOOP_F, 1.46), r, FRAME)
weld(V(0, -.912, 1.38), r)


# --- Floor, body panels and skid plates --------------------------------------
box(V(0, -.10, .325), (1.20, 1.24, .012), ALUM, .003)
for k in range(9):
    box(V(-.48 + k * .12, -.10, .316), (.020, 1.16, .010), ALUM, .004)
box(V(0, .43, .366), (1.12, .42, .008), ALUM, .003)             # raised foot boards
for f in (.25, .60):
    box(V(0, f, .348), (1.10, .030, .034), FRAME, .004)
skid = [(.54, .59, .318), (1.05, .43, .365), (1.70, .350, .447)]
for (f0, x0, u0), (f1, x1, u1) in zip(skid, skid[1:]):
    panel([V(-x0, f0, u0), V(x0, f0, u0), V(x1, f1, u1), V(-x1, f1, u1)], ALUM, .007, cuts=6)
    for s in (-1, 1):
        for t in (.15, .5, .85):
            bolt(V(s * (x0 + (x1 - x0) * t - .035), f0 + (f1 - f0) * t, u0 + (u1 - u0) * t - .007), (0, 0, -1), .008)
panel([V(-.350, 1.70, .447), V(.350, 1.70, .447), V(.345, 1.745, .55), V(-.345, 1.745, .55)], ALUM, .007, cuts=4)
# Bonnet: two long, softly crowned sheets that end in a wide, blunt nose.
for f0, f1 in ((1.095, .44), (1.70, 1.105)):
    (x0, u0), (x1, u1) = bonnet(f0), bonnet(f1)
    panel([V(-x0, f0, u0), V(x0, f0, u0), V(x1, f1, u1), V(-x1, f1, u1)], SAND, .006, crown=.026, cuts=14)
for s in (-1, 1):
    # Flat tub sides from the nose to the main hoop.
    front = [V(s * .400, 1.70, .485), V(s * .478, 1.105, .405), V(s * .492, 1.105, .795), V(s * .412, 1.70, .672)]
    panel(front if s > 0 else [front[1], front[0], front[3], front[2]], SAND, .005, crown=.004, cuts=8)
    middle = [V(s * .480, 1.095, .403), V(s * .630, .555, .345), V(s * .630, .500, .915), V(s * .494, 1.095, .797)]
    panel(middle if s > 0 else [middle[1], middle[0], middle[3], middle[2]], SAND, .005, crown=.006, cuts=8)
    door = [V(s * .662, HOOP_F + .03, .345), V(s * .662, .54, .345), V(s * .682, .27, .725), V(s * .682, -.57, .725)]
    panel(door if s < 0 else [door[1], door[0], door[3], door[2]], SAND, .005, crown=.004, cuts=10)
    corner = [V(s * .640, .545, .36), V(s * .666, .53, .36), V(s * .684, .285, .725), V(s * .632, .485, .905)]
    panel(corner if s > 0 else [corner[1], corner[0], corner[3], corner[2]], SAND, .004, cuts=6)
    for f in (.52, 1.03, 1.17, 1.64):
        x, u = bonnet(f)
        x, u = x - .035, u + .010
        lathe(V(s * x, f, u), (0, -.20, 1), [(0, .017), (.006, .016), (.010, .010)], STEEL, sides=18)
        rod(V(s * x - .018, f, u + .013), V(s * x + .018, f, u + .013), .0028, STEEL, sides=8)
    for f in (-.62, -.30, .02, .34):
        bolt(V(s * .673, f, .40), (s, 0, 0), .0065)
    for f, x, u in ((1.62, .410, .52), (1.62, .418, .645), (1.17, .474, .44), (1.17, .487, .755), (1.03, .503, .44), (1.03, .515, .78)):
        bolt(V(s * x, f, u), (s, 0, 0), .0065)
panel([V(-.398, 1.712, .485), V(.398, 1.712, .485), V(.408, 1.706, .678), V(-.408, 1.706, .678)][::-1], SAND, .005, cuts=6)
for k in range(5):
    box(V(0, 1.716, .535 + k * .024), (.46, .012, .010), BLACK, .003, tilt(-30))
# Louvred cooling outlet in the bonnet.
box(V(0, .80, .878), (.34, .26, .016), BLACK, .008, tilt(-11.5))
for k in range(7):
    box(V(0, .705 + k * .032, .913 - k * .0065), (.30, .030, .005), TRIM, .002, tilt(-40))


# --- Front bumper, winch and lamps ---------------------------------------------
for u, wide, front in ((.505, .47, 1.815), (.605, .50, 1.825)):
    pipe([V(-.375, 1.66, u - .02), V(-wide, front - .05, u), V(-wide + .10, front, u), V(wide - .10, front, u), V(wide, front - .05, u),
          V(.375, 1.66, u - .02)], R, corner=.07)
pipe([V(-.43, 1.822, .605), V(-.42, 1.800, .835), V(.42, 1.800, .835), V(.43, 1.822, .605)], .019, corner=.06)
for s in (-1, 1):
    for x in (.14, .34):
        rod(V(s * x, 1.818, .505), V(s * x, 1.825, .605), r, FRAME)
    rod(V(s * .38, 1.80, .83), V(s * .385, 1.68, .665), r, FRAME)
    lathe(V(s * .40, 1.825, .455), (0, -1, 0), [(0, .036), (.012, .040), (.024, .036), (.024, .022), (.012, .019), (0, .022)],
          FIRE, sides=20, closed=True)
    lathe(V(s * .462, 1.785, .655), (0, -1, 0), [(0, .012), (.02, .024), (.034, .024), (.042, .016), (.044, .002)], AMBER, sides=20)
assembly_at(-.105, -.030)
rod(V(-.11, 1.865, .585), V(.11, 1.865, .585), .043, STEEL, sides=24)
for k in range(12):
    lathe(V(-.099 + k * .018, 1.865, .585), (1, 0, 0), [(-.006, .044), (0, .049), (.006, .044)], ALUM, sides=22)
box(V(-.175, 1.865, .60), (.12, .12, .125), CAST, .018)
box(V(.165, 1.865, .60), (.10, .115, .12), BLACK, .018)
assembly_at(0, 0)


def lamp(centre, wide=.165, high=.105):
    """Rectangular driving lamp with a stone guard."""
    c = Vector(centre)
    pillow(c + V(0, -.050, 0), (wide * .86, .10, high * .86), BLACK, power=5)
    box(c, (wide, .030, high), BLACK, .010)
    pillow(c + V(0, .010, 0), (wide * .88, .022, high * .84), GLASS, power=9)
    for k in (-1, 0, 1):
        box(c + V(0, .024, k * high * .27), (wide * .96, .004, .004), BLACK, .001)
        box(c + V(k * wide * .27, .024, 0), (.004, .004, high * .96), BLACK, .001)


for x in (-.300, -.100, .100, .300):
    lamp(V(x, 1.800, .725))
    rod(V(x, 1.775, .615), V(x, 1.775, .68), .010, STEEL)


# --- Wheels -----------------------------------------------------------------------
def wheel(group, centre, radius, width, outer, basis=None):
    """Bead-lock alloy with a directional desert tyre. outer: side of the dish."""
    centre = Vector(centre)
    basis = basis or Matrix.Identity(3)
    axis = basis @ Vector((1, 0, 0))
    rim = radius * .535
    half = width / 2

    def at(x, rad, angle):
        return centre + basis @ Vector((x, rad * cos(angle), rad * sin(angle)))

    # Carcass with a real sidewall curve: bead, bulge, shoulder, crown.
    profile = [(.74, rim * .99), (.86, rim * 1.06), (.965, radius * .66), (1.0, radius * .74), (.99, radius * .82),
               (.93, radius * .89), (.82, radius * .935), (.60, radius * .952), (.30, radius * .960), (0, radius * .962)]
    outline = [(x * half, rad) for x, rad in profile] + [(-x * half, rad) for x, rad in reversed(profile[:-1])]
    outline += [(-half * .60, rim * .97), (half * .60, rim * .97)]
    lathe(centre, axis, outline, RUBBER, group, 72, closed=True)
    for s in (-1, 1):
        for rad, bump in ((.70, .0035), (.785, .004)):
            lathe(centre, axis, [(s * half * .985, radius * (rad - .010)), (s * (half + bump), radius * rad),
                                 (s * half * .985, radius * (rad + .010))], RUBBER, group, 72, closed=True)
    # Tread: staggered centre blocks, shoulder blocks and side biters.
    count = 30
    for k in range(count):
        angle = 2 * pi * k / count
        for row, length, wide, turn in ((-.21, .118, .24, .30), (.21, .118, .24, -.30), (-.70, .100, .30, .10), (.70, .100, .30, -.10)):
            a = angle + (pi / count if row > 0 else 0) + (.35 * pi / count if abs(row) > .5 else 0)
            height = radius * (.955 if abs(row) < .5 else .938)
            radial = Vector((0, cos(a), sin(a)))
            along = Vector((0, -sin(a), cos(a)))
            sideways = Vector((1, 0, 0))
            x_axis = sideways * cos(turn) + along * sin(turn)
            y_axis = along * cos(turn) - sideways * sin(turn)
            lean = 0 if abs(row) < .5 else (.16 if row > 0 else -.16)
            z_axis = (radial * cos(lean) + sideways * sin(lean)).normalized()
            matrix = Matrix((x_axis, y_axis, z_axis)).transposed()
            lug = radius * (1.0 if abs(row) < .5 else .985) - height + .006
            box(at(row * half, height + lug / 2 - .006, a), (width * wide, radius * length * 1.12, lug + .008), RUBBER, .004,
                basis @ matrix, group, segments=1)
        for s in (-1, 1):
            a = angle + (pi / count if s > 0 else 0)
            if k % 2 == 0:
                radial = Vector((0, cos(a), sin(a)))
                along = Vector((0, -sin(a), cos(a)))
                matrix = Matrix((Vector((1, 0, 0)), along, radial)).transposed()
                box(at(s * half * .955, radius * .868, a), (.014, radius * .085, radius * .075), RUBBER, .003, basis @ matrix, group, 1)
    # Rim barrel, deep dish on the outer side.
    o = outer
    lathe(centre, axis, [(-o * half * .80, rim * .93), (-o * half * .84, rim * 1.04), (-o * half * .72, rim * 1.02),
                         (-o * half * .60, rim * .90), (o * half * .50, rim * .86), (o * half * .70, rim * .92),
                         (o * half * .80, rim * 1.0), (o * half * .80, rim * .90), (o * half * .52, rim * .82),
                         (-o * half * .60, rim * .85)], RIM, group, 60, closed=True)
    lathe(centre, axis, [(o * half * .80, rim * .885), (o * (half * .80 + .012), rim * .895), (o * (half * .80 + .012), rim * 1.055),
                         (o * half * .80, rim * 1.065)], ALUM, group, 60, closed=True)
    for k in range(20):
        a = 2 * pi * k / 20
        bolt(at(o * (half * .80 + .012), rim * .975, a), axis * o, .0052, group)
    # Eight formed spokes around lightening holes.
    spokes = 8
    for k in range(spokes):
        a = 2 * pi * k / spokes
        rings = []
        for rad, x, wide, thick in ((.24, .44, .19, .026), (.42, .47, .105, .022), (.62, .46, .085, .018), (.84, .40, .135, .014)):
            middle = at(o * half * x, rim * rad, a)
            along = basis @ Vector((0, -sin(a), cos(a)))
            ring = []
            for j in range(12):
                b = 2 * pi * j / 12
                ring.append(middle + along * (rim * wide * cos(b)) + axis * (thick * sin(b) * (1 if sin(b) * o > 0 else .5)))
            rings.append(ring)
        loft(rings, RIM, group)
    lathe(centre, axis, [(o * half * .10, rim * .30), (o * half * .44, rim * .30), (o * half * .56, rim * .27), (o * half * .58, rim * .16)],
          RIM, group, 36)
    lathe(centre, axis, [(o * half * .56, rim * .135), (o * half * .70, rim * .130), (o * half * .74, rim * .10), (o * half * .745, rim * .01)],
          BLACK, group, 28)
    for k in range(5):
        bolt(at(o * half * .57, rim * .205, 2 * pi * k / 5), axis * o, .0085, group)
    if basis == Matrix.Identity(3):
        # Vented disc on the inner side.
        lathe(centre, axis, [(-o * .034, rim * .34), (-o * .034, rim * .74), (-o * .020, rim * .74), (-o * .020, rim * .34)],
              STEEL, group, 40, closed=True)


def spring(a, b, coil_radius, turns, wire, material=COIL):
    a, b = Vector(a), Vector(b)
    d, u, w = frame_of(b - a)
    length = (b - a).length
    steps = turns * 14
    sweep([a + d * (length * i / steps) + coil_radius * (cos(2 * pi * turns * i / steps) * u + sin(2 * pi * turns * i / steps) * w)
           for i in range(steps + 1)], wire, material, sides=6)


def coilover(a, b, reservoir=None):
    """Long-travel damper: a at the arm, b at the frame."""
    a, b = Vector(a), Vector(b)
    d = (b - a).normalized()
    length = (b - a).length
    rod(a, a + d * length * .50, .010, STEEL, sides=14)
    rod(a + d * length * .42, b, .027, ALUM, sides=20)
    for t in (.10, .93):
        lathe(a + d * (length * t - .006), d, [(0, .050), (.006, .054), (.012, .050)], BLACK, sides=26)
    lathe(a + d * (length * .60), d, [(0, .044), (.010, .046), (.020, .044)], BLACK, sides=26)
    spring(a + d * length * .115, a + d * length * .60, .045, 5, .0068)
    spring(a + d * length * .625, a + d * length * .925, .045, 4, .0060)
    for p in (a, b):
        rod(p - Vector((0, .026, 0)), p + Vector((0, .026, 0)), .016, STEEL, sides=16)
        rod(p - Vector((0, .036, 0)), p + Vector((0, .036, 0)), .007, STEEL, sides=8)
    if reservoir is not None:
        part(None)
        bottom, top = [Vector(p) for p in reservoir]
        rod(bottom, top, .024, ALUM, sides=20)
        for p, direction in ((bottom, bottom - top), (top, top - bottom)):
            lathe(p, direction, [(0, .025), (.010, .023), (.014, .014)], BLACK, sides=20)
        sweep(bend([b - d * .03, b - d * .02 + (top - b) * .4 + Vector((0, 0, .05)), top + Vector((0, 0, .03)), top], .05, .02), .006, STEEL, sides=8)


wheel_nodes = []
for name, side, front in [('wheel_FL', -1, True), ('wheel_FR', 1, True), ('wheel_RL', -1, False), ('wheel_RR', 1, False)]:
    f = layout.HALF_WHEELBASE if front else -layout.HALF_WHEELBASE
    radius = layout.FRONT_RADIUS if front else layout.REAR_RADIUS
    width = layout.FRONT_WIDTH if front else layout.REAR_WIDTH
    x = side * layout.HALF_TRACK
    centre = V(x, f, radius)
    wheel_nodes.append((name, centre, radius, width, front))
    wheel(name, centre, radius, width, side)
    inner = x - side * (width / 2 + .012)
    if front:
        # Double wishbones, kingpin, rack steering.
        tag = 'suspension_' + name[-2:]
        low, high = V(inner, f, radius - .115), V(inner - side * .012, f - .015, radius + .13)
        part(tag + '_hub', centre)
        rod(low, high, .024, CAST, sides=18)
        rod(V(inner, f, radius), centre, .040, CAST, sides=20)
        lathe(V(inner - side * .01, f, radius), (side, 0, 0), [(0, .050), (.02, .072), (.04, .072), (.05, .058)], CAST, sides=28)
        part(tag + '_arms', V(side * .345, f, radius), V(inner, f, radius))
        for hinge_u, hinge_x, joint, size in ((.475, .33, low, .017), (.70, .335, high, .014)):
            fore, aft = V(side * hinge_x, f + .16, hinge_u), V(side * (hinge_x + .035), f - .20, hinge_u)
            pipe([fore, fore.lerp(joint, .6), joint], size, FRAME, corner=.05)
            pipe([aft, aft.lerp(joint, .6), joint], size, FRAME, corner=.05)
            rod(fore.lerp(joint, .45), aft.lerp(joint, .45), size * .8, FRAME)
            weld(joint, .022, STEEL)
            for p in (fore, aft):
                rod(p - Vector((0, .030, 0)), p + Vector((0, .030, 0)), .023, BLACK, sides=18)
        rack = V(side * .24, f - .10, .56)
        arm = V(inner - side * .02, f - .105, radius + .02)
        part(tag + '_hub', centre)
        rod(V(inner - side * .01, f, radius + .02), arm, .015, CAST)
        box(V(inner - side * .015, f - .085, radius + .055), (.060, .075, .105), CAST, .014)
        part(tag + '_tie_rod', rack, V(arm.x, f - .10, .56))
        rod(rack, arm, .0095, STEEL, sides=12)
        weld(arm, .013, STEEL)
        sweep([rack.lerp(arm, .02 + k * .012) for k in range(13)], lambda t: .021 + .006 * (round(t * 12) % 2), BLACK, sides=16)
        foot, eye = low.lerp(V(side * .34, f, .475), .32) + Vector((0, 0, .02)), V(side * .482, f - .035, .985)
        share = (abs(foot.x) - .345) / (abs(inner) - .345)
        part(tag + '_coilover', eye, eye + Vector((0, 0, (foot.z - eye.z) / share)))
        coilover(foot, eye, (V(side * .535, f - .165, .80), V(side * .528, f - .150, .95)))
        part(None)
        # Shock tower: a hoop standing over the bonnet's edge.
        pipe([V(side * .455, f - .30, .775), V(side * .482, f - .10, 1.005), V(side * .482, f + .03, 1.005), V(side * .400, f + .235, .665)], .019, FRAME, corner=.06)
        part(tag + '_hose', V(side * .40, f, radius), V(inner, f, radius))
        sweep(bend([V(inner - side * .02, f - .09, radius + .10), V(side * .56, f - .16, .74), V(side * .40, f - .20, .66)], .08, .03), .0055, BLACK, sides=8)
        part(None)
    else:
        # Long trailing arm, coilover plus bypass damper, exposed half shaft.
        hub = V(inner, f, radius)
        tag = 'suspension_' + name[-2:]
        pivot = V(side * .50, TAIL_F - .60, .42)
        level = V(0, f, pivot.z)
        part(tag + '_arm', V(0, TAIL_F - .60, pivot.z), level)
        pipe([pivot, V(side * .58, TAIL_F - .98, .40), hub + Vector((0, 0, -.045))], .030, FRAME, corner=.12)
        rod(pivot - Vector((.045, 0, 0)), pivot + Vector((.045, 0, 0)), .036, BLACK, sides=22)
        part(tag + '_link', V(0, TAIL_F - .80, pivot.z), level)
        pipe([V(side * .34, TAIL_F - .80, .45), V(side * .50, TAIL_F - 1.10, .42), hub + Vector((0, 0, -.045))], .022, FRAME, corner=.10)
        part(tag + '_hub', centre)
        box(hub + Vector((-side * .02, 0, -.02)), (.055, .17, .20), FRAME, .022)
        lathe(hub - Vector((side * .05, 0, 0)), (side, 0, 0), [(0, .045), (.02, .075), (.05, .080), (.062, .055)], CAST, sides=30)
        rod(hub, centre, .042, CAST, sides=20)
        shaft_in = V(side * .135, f, .50)
        shaft_out = hub - Vector((side * .05, 0, 0))
        part(tag + '_shaft', shaft_in, V(shaft_out.x, f, shaft_in.z))
        rod(shaft_in, shaft_out, .0165, STEEL, sides=16)
        for start, towards in ((shaft_in, shaft_out), (shaft_out, shaft_in)):
            sweep([start.lerp(towards, k * .022) for k in range(9)], lambda t: (.052 - .026 * t) + .004 * (round(t * 8) % 2), BLACK, sides=22)

        def share(point):
            """How far the trailing arm moves this point, relative to the wheel."""
            return (point - pivot).y / (level - pivot).y

        def upright(suffix, foot, eye):
            part(tag + suffix, eye, eye + Vector((0, 0, (foot.z - eye.z) / share(foot))))

        foot, eye = V(side * .655, TAIL_F - 1.20, .455), V(side * .545, TAIL_F - .98, 1.21)
        upright('_coilover', foot, eye)
        coilover(foot, eye, (V(side * .60, TAIL_F - .865, 1.02), V(side * .585, TAIL_F - .86, 1.19)))
        top, bottom = V(side * .50, TAIL_F - 1.56, 1.10), V(side * .665, TAIL_F - 1.47, .47)
        upright('_damper', bottom, top)
        rod(bottom, bottom.lerp(top, .45), .012, STEEL)
        rod(bottom.lerp(top, .36), top, .030, ALUM, sides=22)
        d = (top - bottom).normalized()
        for k, (t, l) in enumerate(((.42, .30), (.46, .25), (.40, .35))):
            offset = Matrix.Rotation(radians(120 * k + 40), 3, d) @ d.cross(Vector((0, 0, 1))).normalized() * .040
            rod(bottom.lerp(top, t) + offset, bottom.lerp(top, t + l) + offset, .0085, STEEL, sides=10)
        part(None)
        weld(top, .020)
        rod(V(side * .545, TAIL_F - .98, 1.21), V(side * .50, TAIL_F - 1.03, 1.30), .017, FRAME)
        rod(top, V(side * .44, TAIL_F - 1.70, 1.02), .017, FRAME)
        part(tag + '_hub', centre)
        box(V(inner - side * .035, f + .115, radius + .06), (.060, .080, .110), CAST, .014)
        # Limiting strap.
        upright('_strap', V(side * .60, TAIL_F - 1.27, .50), V(side * .50, TAIL_F - 1.36, 1.10))
        strap([V(side * .60, TAIL_F - 1.27, .50), V(side * .56, TAIL_F - 1.30, .78), V(side * .50, TAIL_F - 1.36, 1.10)], .035, BELT)
        part(None)
rod(V(-.24, layout.HALF_WHEELBASE - .10, .56), V(.24, layout.HALF_WHEELBASE - .10, .56), .021, CAST, sides=18)


assembly_at(layout.COCKPIT_F, layout.COCKPIT_U)


# --- Seats and harness ------------------------------------------------------------
def seat(s):
    x = s * layout.SEAT_X
    lean = tilt(layout.SEAT_LEAN_DEG)
    base = V(x, layout.SEAT_F, layout.CUSHION_TOP)
    for side in (-1, 1):
        rod(V(x + side * .17, .24, .475), V(x + side * .17, -.36, .475), .013, STEEL)
    # One-piece shell, then separate cushions with stitched seams.
    pillow(base + V(0, -.02, -.085), (.47, .56, .15), BLACK, tilt(6), power=5)
    seams = lambda px, py: .010 * max(0, 1 - abs((py * 4) % 1 - .5) / .5 * 6) if abs(px) < .62 else 0
    pillow(base + V(0, .03, -.045), (.36, .48, .10), INSERT, tilt(6), power=5, cuts=16, groove=seams)
    for side in (-1, 1):
        pillow(base + V(side * .195, .03, -.030), (.095, .50, .135), FABRIC, tilt(6), power=3.2)
    pillow(base + V(0, .285, -.040), (.40, .085, .105), FABRIC, tilt(10), power=3)

    hinge = V(x, layout.SEAT_F - .235, layout.CUSHION_TOP - .02)

    def back(px, forward, along):
        """Point on the raked backrest."""
        return hinge + lean @ Vector((px, -forward, along))
    # local axes for cushions lying on the backrest: thickness is forward
    pillow(back(0, -.075, .36), (.50, .13, .80), BLACK, lean, power=6)
    pillow(back(0, .005, .335), (.30, .085, .56), INSERT, lean, power=5, cuts=16)
    for along in (.14, .24, .34, .44, .54):
        rod(back(-.135, .046, along), back(.135, .046, along), .0035, BLACK, sides=8)
    for side in (-1, 1):
        pillow(back(side * .195, .030, .30), (.10, .155, .50), FABRIC, lean, power=3.2)
        pillow(back(side * .185, .005, .615), (.13, .10, .15), FABRIC, lean, power=3)
    pillow(back(0, .000, .665), (.24, .085, .10), FABRIC, lean, power=3.5)
    pillow(back(0, .010, .800), (.27, .095, .165), FABRIC, lean, power=3.6)
    for side in (-1, 1):
        # Shoulder belts from the hoop bar through the shell and down the back.
        strap([V(x + side * .085, -.48, 1.05), back(side * .085, -.10, .60), back(side * .085, .062, .585),
               back(side * .080, .070, .30), back(side * .045, .110, .075)], .048)
        box(back(side * .082, .076, .42), (.060, .012, .040), STEEL, .004, lean)
        strap([V(x + side * .235, -.24, .50), base + V(side * .215, -.10, .055), base + V(side * .11, .00, .022), base + V(side * .03, .03, .020)],
              .048, side=(0, 1, 0))
    lathe(base + V(0, .035, .012), (0, 0, 1), [(0, .034), (.014, .034), (.020, .026), (.021, .002)], STEEL, sides=24)
    box(base + V(0, .035, .034), (.024, .024, .006), FIRE, .003)


mirrored(seat)

# --- Dashboard, steering, pedals ------------------------------------------------
DASH = V(0, .66, .965)
panel([V(-.55, .610, .860), V(.55, .610, .860), V(.55, .625, 1.050), V(-.55, .625, 1.050)][::-1], BLACK, .008, cuts=10)
pipe([V(-.56, .625, 1.062), V(.56, .625, 1.062)], .013, BLACK)


def gauge(x, u, radius, needle):
    face = V(x, .606, u)
    lathe(face, (0, 1, 0), [(0, radius * 1.12), (.012, radius * 1.12), (.016, radius * 1.0), (.012, radius * .95)], ALUM, sides=36)
    lathe(face, (0, 1, 0), [(.004, radius * .96), (.010, radius * .95)], DIAL, sides=36)
    for k in range(13):
        a = radians(225 - 270 * k / 12)
        big = k % 3 == 0
        centre = face + Vector((cos(a) * radius * .80, .0115, sin(a) * radius * .80))
        box(centre, (radius * (.20 if big else .12), .0015, radius * (.055 if big else .03)), MARK, 0, Matrix.Rotation(-a, 3, 'Y'))
    a = radians(needle)
    tip = face + Vector((cos(a) * radius * .72, .0135, sin(a) * radius * .72))
    rod(face + Vector((0, .0135, 0)), tip, .0016, FIRE, sides=6, step=1)
    lathe(face, (0, 1, 0), [(.011, .006), (.017, .005)], BLACK, sides=14)


gauge(-.31, .972, .056, 160)
gauge(-.185, .985, .038, 110)
gauge(-.10, .985, .038, 65)
gauge(-.435, .985, .038, 200)
box(V(.085, .600, .965), (.20, .022, .125), BLACK, .010)
box(V(.085, .588, .965), (.176, .004, .102), DIAL, .002)
for a, b in [((.02, .93), (.06, .97)), ((.06, .97), (.10, .955)), ((.10, .955), (.15, .995))]:
    rod(V(a[0], .5855, a[1]), V(b[0], .5855, b[1]), .0016, AMBER, sides=6, step=1)
for k in range(6):
    x = .245 + k * .045
    box(V(x, .602, .925), (.030, .014, .040), BLACK, .004)
    box(V(x, .592, .930), (.018, .008, .022), BLACK, .003, tilt(14 if k % 2 else -14))
    box(V(x, .598, .955), (.010, .004, .005), AMBER if k < 2 else MARK, .001)
pipe([V(.24, .60, 1.012), V(.24, .545, 1.018), V(.50, .545, 1.018), V(.50, .60, 1.012)], .011, FRAME, corner=.04)

wheel_c = V(-layout.SEAT_X, layout.STEERING_F, layout.STEERING_U)
column = V(0, layout.STEERING_LEAN[0], layout.STEERING_LEAN[1]).normalized()   # towards the driver
_, su, sw = frame_of(column, (1, 0, 0))
rim_points = [wheel_c + layout.STEERING_RADIUS * (cos(2 * pi * k / 56) * su + sin(2 * pi * k / 56) * sw) for k in range(56)]
sweep(rim_points, .0145, BLACK, sides=14, closed=True)
for k in range(3):
    a = radians(90 + 120 * k)
    out = wheel_c + layout.STEERING_RADIUS * (cos(a) * sw + sin(a) * su)
    middle = wheel_c - column * .035
    strap([middle, middle.lerp(out, .5) - column * .012, out], .030, ALUM, .004, side=column.cross(out - wheel_c))
lathe(wheel_c - column * .050, column, [(0, .040), (.020, .042), (.030, .032), (.032, .002)], BLACK, sides=28)
rod(wheel_c - column * .05, wheel_c - column * .36, .016, CAST)
rod(wheel_c - column * .10, wheel_c - column * .20, .030, BLACK, sides=20)
for s, tip in ((-1, .030), (1, -.010)):
    a = wheel_c - column * .13
    rod(a, a + V(s * .145, 0, tip), .0055, BLACK, sides=10)
for x, wide in ((-.42, .055), (-.315, .070), (-.215, .050)):
    pedal = V(x, layout.PEDAL_F, layout.PEDAL_U)
    pipe([pedal + V(0, .07, .22), pedal + V(0, .06, .08), pedal + V(0, .012, 0)], .008, STEEL, corner=.04)
    box(pedal, (wide, .010, .085), BLACK, .003, tilt(24))
    for k in range(5):
        box(pedal + V(0, -.007, -.030 + k * .015) , (wide * .85, .006, .005), STEEL, .001, tilt(24))
rod(V(-.46, layout.PEDAL_F + .07, layout.PEDAL_U + .22), V(-.17, layout.PEDAL_F + .07, layout.PEDAL_U + .22), .011, STEEL)
box(V(.28, .84, .55), (.42, .012, .16), ALUM, .004, tilt(35))           # passenger foot rest
# Gear lever, handbrake and switch panel between the seats.
box(V(0, .10, .500), (.10, .60, .085), BLACK, .02)
lathe(V(0, .20, .540), (0, 0, 1), [(0, .040), (.012, .036), (.022, .030), (.034, .024), (.046, .017), (.056, .012)], BLACK, sides=22)
pipe([V(0, .20, .575), V(0, .19, .68), V(0, .13, .78)], .0085, STEEL, corner=.05)
lathe(V(0, .13, .775), (0, .3, 1), [(0, .012), (.012, .022), (.030, .024), (.046, .016), (.050, .002)], BLACK, sides=24)
pipe([V(.035, -.02, .535), V(.035, .02, .575), V(.035, .22, .695)], .010, STEEL, corner=.04)
rod(V(.035, .13, .641), V(.035, .235, .704), .0145, BLACK, sides=16)
# Extinguisher on the passenger's floor.
rod(V(.52, -.02, .51), V(.52, .26, .51), .046, FIRE, sides=26)
lathe(V(.52, .26, .51), (0, -1, 0), [(0, .046), (.020, .040), (.034, .018), (.060, .016), (.062, .004)], FIRE, sides=26)
box(V(.52, .335, .53), (.020, .045, .030), BLACK, .005)
for f in (.03, .20):
    lathe(V(.52, f, .51), (0, -1, 0), [(-.010, .0475), (-.010, .050), (.010, .050), (.010, .0475)], STEEL, sides=28, closed=True)


assembly_at(0, 0)


def mirror_arm(s):
    pipe([V(s * .578, .40, 1.05), V(s * .70, .40, 1.09), V(s * .76, .38, 1.13)], .009, FRAME, corner=.05)
    pillow(V(s * .80, .375, 1.155), (.175, .055, .115), BLACK, Matrix.Rotation(-s * .20, 3, 'Z'), power=4.5)
    box(V(s * .795, .346, 1.155), (.150, .004, .092), STEEL, .002, Matrix.Rotation(-s * .20, 3, 'Z'))


mirrored(mirror_arm)

# --- Flat-four engine behind the axle -------------------------------------------
assembly_at(TAIL_F, 0)
E_F = -1.70
box(V(0, -1.20, .50), (.20, .44, .24), CAST, .05)                       # gearbox
lathe(V(0, -1.36, .50), (1, 0, 0), [(-.135, .070), (-.120, .125), (-.030, .150), (.030, .150), (.120, .125), (.135, .070)], CAST, sides=36)
lathe(V(0, -1.42, .52), (0, 1, 0), [(0, .13), (.05, .185), (.10, .195)], CAST, sides=40)      # bell housing
for k in range(7):
    box(V(-.09 + k * .03, -1.20, .50), (.008, .40, .256), CAST, .003)
box(V(0, E_F, .54), (.30, .36, .30), CAST, .035)
box(V(0, E_F, .405), (.24, .30, .045), ALUM, .015)
for k in range(8):
    box(V(0, E_F - .13 + k * .037, .378), (.22, .006, .022), ALUM, .002)


def cylinder_bank(s):
    for f in (E_F + .095, E_F - .095):
        rod(V(s * .14, f, .55), V(s * .37, f, .55), .050, CAST, sides=20)
        for k in range(11):
            x = .165 + k * .0165
            lathe(V(s * x, f, .55), (1, 0, 0), [(-.0028, .056), (-.0028, .079), (.0028, .079), (.0028, .056)], ALUM, sides=20, closed=True)
        lathe(V(s * .395, f + .03, .63), (s * .35, 0, 1), [(0, .012), (.03, .012), (.034, .018), (.06, .016), (.075, .006)], BLACK, sides=14)
    box(V(s * .385, E_F, .55), (.075, .33, .165), CAST, .014)
    for k in range(9):
        box(V(s * .385, E_F - .14 + k * .035, .55), (.092, .008, .176), CAST, .002)
    pillow(V(s * .440, E_F, .515), (.070, .34, .110), SHROUD, power=5)
    rod(V(s * .455, E_F - .17, .495), V(s * .455, E_F + .17, .495), .004, STEEL, sides=8)
    # Cooling-air tinware and intake down to the heads.
    panel([V(s * .16, E_F - .18, .665), V(s * .16, E_F + .18, .665), V(s * .40, E_F + .17, .645), V(s * .40, E_F - .17, .645)][::1 if s < 0 else -1],
          SHROUD, .004, crown=.008, cuts=6)
    pipe([V(s * .10, E_F + .02, .92), V(s * .23, E_F, .90), V(s * .34, E_F, .74), V(s * .355, E_F, .64)], .019, ALUM, corner=.08)
    # Exhaust headers into a collector and a raised stinger.
    collector = V(s * .24, -2.00, .455)
    for k, f in enumerate((E_F + .095, E_F - .095)):
        pipe([V(s * .385, f, .475), V(s * (.415 + .02 * k), f - .01, .405 + .012 * k), V(s * (.37 - .05 * k), -1.93, .40 + .035 * k), collector], .0175, EXHAUST, corner=.07)
    pipe([collector, V(s * .17, -2.045, .48), V(s * .155, -2.05, .62), V(s * .155, -2.03, .70)], .024, EXHAUST, corner=.06)
    rod(V(s * .155, -2.035, .68), V(s * .155, -1.995, .925), .043, SHROUD, sides=28)
    for u in (.70, .90):
        t = (u - .68) / .245
        lathe(V(s * .155, -2.035 + .04 * t, u), (0, -.16, 1), [(-.008, .044), (-.008, .0475), (.008, .0475), (.008, .044)], STEEL, sides=28, closed=True)
    pipe([V(s * .155, -1.995, .925), V(s * .155, -1.99, .985), V(s * .165, -2.03, 1.02)], .021, EXHAUST, corner=.04)
    lathe(V(s * .165, -2.0295, 1.0195), (s * .04, 1, .85), [(0, .0165), (.0015, .001)], BLACK, sides=16)


mirrored(cylinder_bank)
# Doghouse fan shroud, fan, belt drive and twin-throat carburettor.
lathe(V(0, E_F + .20, .87), (0, 1, 0), [(0, .150), (.02, .166), (.15, .170), (.175, .155), (.178, .110)], SHROUD, sides=48)
box(V(0, E_F + .115, .735), (.44, .155, .17), SHROUD, .045)
for k in range(14):
    a = 2 * pi * k / 14
    centre = V(0, E_F + .026, .87) + Vector((cos(a) * .068, 0, sin(a) * .068))
    box(centre, (.072, .010, .024), ALUM, .003, Matrix.Rotation(-a, 3, 'Y') @ Matrix.Rotation(.6, 3, 'X'))
lathe(V(0, E_F + .03, .87), (0, 1, 0), [(0, .036), (.03, .034), (.036, .020)], ALUM, sides=24)
for u, rad in ((.87, .058), (.56, .082)):
    lathe(V(0, -1.905, u), (0, 1, 0), [(-.012, rad), (-.010, rad * 1.02), (-.003, rad * .88), (.003, rad * .88), (.010, rad * 1.02), (.012, rad)], STEEL, sides=36)
    bolt(V(0, -1.917, u), (0, 1, 0), .012)
rod(V(0, E_F - .02, .87), V(0, -1.90, .87), .055, CAST, sides=26)
belt = [V(-.053, -1.905, .87)] + [V(cos(a) * .053, -1.905, .87 + sin(a) * .053) for a in [pi - k * pi / 10 for k in range(1, 10)]] + \
       [V(.053, -1.905, .87)] + [V(cos(a) * .076, -1.905, .56 - sin(a) * .076) for a in [k * pi / 12 for k in range(13)]]
sweep(belt, .006, BLACK, sides=8, closed=True)
box(V(0, E_F + .02, .925), (.105, .115, .075), CAST, .014)
lathe(V(0, E_F + .02, .955), (0, 0, 1), [(0, .040), (.02, .095), (.026, .098), (.028, .092)], ALUM, sides=36)
sweep([V(cos(2 * pi * k / 60) * (.083 + .006 * (k % 2)), E_F + .02 + sin(2 * pi * k / 60) * (.083 + .006 * (k % 2)), 1.012) for k in range(60)], .028, FIRE, sides=8, closed=True, flat=1.0)
lathe(V(0, E_F + .02, 1.036), (0, 0, 1), [(0, .100), (.008, .098), (.013, .080), (.014, .002)], ALUM, sides=36)
bolt(V(0, E_F + .02, 1.050), (0, 0, 1), .009)
# Rear skid, lamps and tow point.
pipe([V(-.38, -1.95, .52), V(-.36, -2.09, .47), V(.36, -2.09, .47), V(.38, -1.95, .52)], R, corner=.08)
panel([V(-.24, -1.50, .355), V(.24, -1.50, .355), V(.20, -1.98, .36), V(-.20, -1.98, .36)], ALUM, .006, cuts=5)
for s in (-1, 1):
    rod(V(s * .22, -1.52, .37), V(s * .30, -2.07, .46), r, FRAME)
    rod(V(s * .22, -1.52, .37), V(s * .40, -1.60, .50), r, FRAME)
    lathe(V(s * .33, -2.005, .86), (0, 1, 0), [(0, .044), (.030, .048), (.040, .046)], BLACK, sides=28)
    lathe(V(s * .33, -2.045, .86), (0, 1, 0), [(0, .042), (.007, .040), (.013, .026), (.014, .002)], RED, sides=28)
    lathe(V(s * .33, -2.005, .775), (0, 1, 0), [(0, .026), (.036, .028), (.043, .020), (.045, .002)], AMBER, sides=22)
    rod(V(s * .33, -1.985, .74), V(s * .33, -1.985, .90), .008, FRAME)
lathe(V(0, -2.105, .47), (0, 0, 1), [(-.014, .030), (0, .040), (.014, .030), (.014, .020), (0, .015), (-.014, .020)], FIRE, sides=24, closed=True)

assembly_at(0, 0)

# --- Fuel cell, rack and expedition load --------------------------------------
box(V(0, -.90, .60), (.80, .24, .46), BLACK, .035)
for x in (-.25, .25):
    strap([V(x, -.778, .37), V(x, -.772, .60), V(x, -.778, .835), V(x, -.90, .842), V(x, -1.02, .835)], .040, BELT)
lathe(V(.33, -.90, .825), (0, 0, 1), [(0, .045), (.018, .045), (.022, .038), (.030, .036), (.034, .002)], STEEL, sides=26)
rack_u = 1.150
pipe([V(-.47, -1.10, rack_u + .02), V(-.47, -1.88, rack_u - .06), V(.47, -1.88, rack_u - .06), V(.47, -1.10, rack_u + .02)], .015, FRAME, corner=.07)
pipe([V(-.47, -1.10, rack_u + .13), V(-.47, -1.88, rack_u + .05), V(.47, -1.88, rack_u + .05), V(.47, -1.10, rack_u + .13)], .012, FRAME, corner=.07)
for f in (-1.10, -1.36, -1.62, -1.87):
    for s in (-1, 1):
        drop = .08 * (-1.10 - f) / .78
        rod(V(s * .47, f, rack_u + .02 - drop), V(s * .47, f, rack_u + .13 - drop), .009, FRAME)
for k in range(9):
    f = -1.14 - k * .09
    box(V(0, f, rack_u + .018 + (f + 1.10) * .103), (.93, .034, .010), ALUM, .003)
for s in (-1, 1):
    rod(V(s * .46, -1.82, rack_u - .055), V(s * .44, -1.80, 1.01), r, FRAME)
spare = V(0, -1.50, rack_u + .115)
lying = Matrix((Vector((0, .103, -.995)), Vector((1, 0, 0)), Vector((0, -.995, -.103)))).transposed()
wheel(CHASSIS, spare, .365, .21, -1, lying)
for angle in (.6, 2.7, 4.7):
    p = Vector((cos(angle), sin(angle), 0))
    strap([spare + p * .36 + Vector((0, 0, -.13)), spare + p * .345 + Vector((0, 0, .112)), spare + p * .20 + Vector((0, 0, .108)),
           spare + p * .02 + Vector((0, 0, .06))], .035, BELT, side=p.cross(Vector((0, 0, 1))))


def roll(a, b, radius, material, straps=2):
    """Rolled canvas with end folds."""
    a, b = Vector(a), Vector(b)
    d, u, w = frame_of(b - a)
    length = (b - a).length
    rings = []
    for i in range(25):
        t = i / 24
        end = min(t, 1 - t)
        rad = radius * (min(1, .55 + end * 9) if end < .05 else 1) * (1 + .018 * sin(23 * t))
        rings.append([a + d * (length * t) + rad * (1 + .030 * sin(3 * q + 9 * t) + .012 * sin(7 * q)) *
                      (cos(q) * u + sin(q) * w) for q in [2 * pi * j / 24 for j in range(24)]])
    loft(rings, material)
    for k in range(straps):
        at = a + d * length * (.22 + .56 * k / max(1, straps - 1))
        lathe(at, d, [(-.018, radius * 1.02), (-.018, radius * 1.065), (.018, radius * 1.065), (.018, radius * 1.02)], BELT, sides=26, closed=True)
        box(at + Vector((0, 0, radius * 1.07)), (.030, .044, .010), STEEL, .003)


def jerrycan(centre, turn=0.0):
    """20-litre can with pressed panel and triple handle."""
    m = Matrix.Rotation(turn, 3, 'Z')
    c = Vector(centre)
    p = lambda x, f, u: c + m @ V(x, f, u)
    pillow(c, (.165, .345, .425), CAN, m, power=9, cuts=10)
    for face in (-1, 1):
        for a, b in (((-.12, -.13), (.12, .13)), ((-.12, .13), (.12, -.13))):
            rod(p(face * .081, a[0], a[1]), p(face * .081, b[0], b[1]), .0085, CAN, sides=10, step=.05)
        pipe([p(face * .080, -.14, -.155), p(face * .080, .14, -.155), p(face * .080, .14, .155), p(face * .080, -.14, .155), p(face * .080, -.14, -.155)],
             .006, CAN, corner=.04, sides=10)
    for x in (-.045, 0, .045):
        pipe([p(x, -.09, .205), p(x, -.08, .248), p(x, .05, .248), p(x, .06, .205)], .009, CAN, corner=.03, sides=10)
    lathe(p(0, .125, .195), m @ V(0, .5, 1), [(0, .034), (.028, .034), (.030, .038), (.042, .038), (.046, .030), (.047, .002)], CAN, sides=22)


def case(centre, size, material):
    """Hinged expedition box with ribs, latches and a handle."""
    c = Vector(centre)
    box(c, size, material, .014)
    box(c + V(0, 0, size[2] * .22), (size[0] * 1.03, size[1] * 1.015, .014), material, .005)
    for t in (-.32, 0, .32):
        box(c + V(0, size[1] * t, size[2] / 2), (size[0] * .86, .030, .010), material, .004)
        for s in (-1, 1):
            box(c + V(s * size[0] / 2, size[1] * t, -size[2] * .16), (.010, .030, size[2] * .50), material, .004)
    for s in (-1, 1):
        for t in (-.18, .18):
            box(c + V(s * (size[0] / 2 + .008), size[1] * t, size[2] * .20), (.010, .032, .050), STEEL, .003)


TRAY = (.80, -.94, .335, .530)      # front, rear, floor and rim of the cargo trays


def side_tray(s):
    """Long tray of expanded metal between the wheels, as on the desert racers of the eighties."""
    fore, aft, floor, rim = TRAY
    x0, x1 = s * .690, s * 1.020
    for u, size in ((floor, .014), (rim, .013)):
        pipe([V(x0, fore, u), V(x1, fore - .10, u), V(x1, aft, u), V(x0, aft, u)], size, FRAME, corner=.03)
    rod(V(x0, fore, rim), V(x0, aft, rim), .010, FRAME)
    rod(V(x0, fore, floor), V(x0, aft, floor), .012, FRAME)
    for f in (fore - .10, .28, -.13, -.54, aft):
        rod(V(x1, f, floor), V(x1, f, rim), .010, FRAME)
        rod(V(s * .63, f, floor), V(x1, f, floor), .011, FRAME)
    rod(V(x0, fore, floor), V(x0, fore, rim), .010, FRAME)
    rod(V(x0, aft, floor), V(x0, aft, rim), .010, FRAME)

    def mesh(at, length, height):
        """Diagonal strands of the expanded metal; at(along, across)."""
        pitch = .058
        for slope in (-1, 1):
            k = -int(height / pitch) - 1
            while k * pitch < length:
                start, end = k * pitch, k * pitch + height
                a, b = max(0, start), min(length, end)
                if b - a > .004:
                    p, q = (a - start, b - start) if slope > 0 else (height - (a - start), height - (b - start))
                    rod(at(a, p), at(b, q), .0032, FRAME, sides=5, step=1)
                k += 1

    mesh(lambda a, h: V(x1, fore - .10 - a, floor + h), fore - .10 - aft, rim - floor)
    mesh(lambda a, h: V(x0 + (x1 - x0) * h / .33, fore - .11 - a, floor), fore - .11 - aft, .33)
    slant = V(x1, fore - .10, floor) - V(x0, fore, floor)
    mesh(lambda a, h: V(x0, fore, floor) + slant * (a / slant.length) + V(0, 0, h), slant.length, rim - floor)
    # Water and fuel stand at the back, lashed to the hoop.
    for x in (.775, .940):
        jerrycan(V(s * x, -.735, floor + .225))
    strap([V(s * .680, -.72, .46), V(s * .682, -.72, .785), V(s * 1.032, -.72, .785), V(s * 1.034, -.72, .46)], .040, BELT, side=(0, 1, 0))


mirrored(side_tray)
u = TRAY[2]
# Left: traction boards against the tub, a rolled tarpaulin and a tool case.
for k in range(2):
    centre = V(-.712 - k * .024, .03, u + .120)
    box(centre, (.012, .98, .20), CAN if k else TRIM, .005)
    for i in range(12):
        for j in range(3):
            box(centre + Vector((-.009, -.44 + i * .080, -.062 + j * .062)), (.012, .042, .030), CAN if k else TRIM, .004, segments=1)
roll(V(-.880, .62, u + .115), V(-.880, .10, u + .115), .105, TAN)
case(V(-.885, -.235, u + .120), (.230, .50, .210), CAN)
strap([V(-1.025, -.235, u + .03), V(-1.012, -.235, u + .232), V(-.76, -.235, u + .240), V(-.700, -.235, u + .22)], .035, BELT, side=(0, 1, 0))
# Right: duffel bags and two cases.
case(V(.855, .335, u + .125), (.290, .44, .220), CAN)
roll(V(.855, .05, u + .125), V(.855, -.46, u + .125), .115, GREEN)
for f in (.24, .43):
    strap([V(1.022, f, u + .05), V(1.008, f, u + .243), V(.702, f, u + .243), V(.695, f, u + .05)], .032, BELT, side=(0, 1, 0))
# Behind the seats: bed rolls on the fuel cell and a coil of rope on the hoop.
roll(V(-.46, -.86, .935), V(.46, -.86, .935), .095, TAN)
roll(V(-.40, -1.035, .925), V(.36, -1.035, .925), .080, GREEN)
for k in range(5):
    centre = V(-.660 - .010 * (k % 2), HOOP_F - .052 - k * .011, 1.02)
    sweep([centre + Vector((0, .095 * cos(q), .120 * sin(q))) for q in [2 * pi * j / 28 for j in range(28)]], .0065, TAN, sides=6, closed=True)
# Shovel along the rear cage.
rod(V(.555, HOOP_F - .06, 1.405), V(.520, -1.42, 1.150), .0145, TAN, sides=14)
panel([V(.455, -1.42, 1.165), V(.595, -1.42, 1.165), V(.565, -1.66, 1.065), V(.470, -1.66, 1.065)], STEEL, .003, crown=.016, cuts=8)

# --- Visor strip on the front roof bar, aerial ------------------------------------
panel([V(-.47, .135, 1.462), V(.47, .135, 1.462), V(.50, .235, 1.405), V(-.50, .235, 1.405)][::-1], BLACK, .003, crown=.004, cuts=8)
for x in (-.36, .36):
    box(V(x, .140, 1.455), (.040, .050, .012), STEEL, .003, tilt(-30))
rod(V(.49, -1.80, 1.02), V(.49, -1.80, 1.12), .017, BLACK)
sweep([V(.49, -1.80 - .16 * (k / 14) ** 2, 1.12 + .72 * k / 14) for k in range(15)], lambda t: .0050 - .0032 * t, BLACK, sides=8)
# Fuel and brake lines clipped along the frame.
for k, x in enumerate((-.578, .578)):
    sweep(bend([V(x, .50, .358), V(x, -.70, .358), V(x * .75, -1.11, .455), V(x * .4, -1.36, .52)], .10, .05), .0055, BLACK if k else STEEL, sides=8)


# --- Merge, shade, bake ---------------------------------------------------------------
asset = bpy.data.collections.new('AOWIS desert buggy')
scene.collection.children.link(asset)


def empty(name, location, parent=None):
    o = bpy.data.objects.new(name, None)
    asset.objects.link(o)
    o.empty_display_size = .1
    if parent:
        o.parent = parent
    o.matrix_world = Matrix.Translation(location)
    bpy.context.view_layer.update()
    return o


root = empty('buggy', Vector())
nodes = {CHASSIS: empty('chassis', Vector(), root)}
centres = {CHASSIS: Vector()}
for name, centre, *_ in wheel_nodes:
    nodes[name] = empty(name, centre, root)
    centres[name] = centre
for name, (fixed, following) in suspension.items():
    nodes[name] = empty(name, fixed, root)
    centres[name] = fixed
    if following is not None:
        empty(name + '_follow', following, nodes[name])
materials = {name: make_material(name) for name in MATERIALS}
objects = []
for (group, material), mesh in parts.items():
    bmesh.ops.remove_doubles(mesh, verts=list(mesh.verts), dist=1e-6)
    bmesh.ops.recalc_face_normals(mesh, faces=list(mesh.faces))
    bmesh.ops.triangulate(mesh, faces=[f for f in mesh.faces if len(f.verts) > 4])
    data = bpy.data.meshes.new(f'{group} | {material}')
    for v in mesh.verts:
        v.co -= centres[group]
    mesh.to_mesh(data)
    mesh.free()
    data.materials.append(materials[material])
    for polygon in data.polygons:
        polygon.use_smooth = True
    if hasattr(data, 'use_auto_smooth'):
        data.use_auto_smooth = True
        data.auto_smooth_angle = radians(38)
    else:
        data.set_sharp_from_angle(angle=radians(38))
    o = bpy.data.objects.new(f'{group} | {material}', data)
    asset.objects.link(o)
    o.parent = nodes[group]
    weighted = o.modifiers.new('Weighted normals', 'WEIGHTED_NORMAL')
    weighted.keep_sharp = True
    bpy.context.view_layer.objects.active = o
    bpy.ops.object.modifier_apply(modifier=weighted.name)
    objects.append((group, material, o))
bpy.context.view_layer.update()


def collision_tree(groups):
    points, faces = [], []
    for group, _, o in objects:
        if group in groups:
            offset = len(points)
            points.extend(centres[group] + v.co for v in o.data.vertices)
            faces.extend([offset + i for i in p.vertices] for p in o.data.polygons)
    return BVHTree.FromPolygons(points, faces)


# Cosine-distributed directions around +Z.
golden = pi * (3 - sqrt(5))
rays = []
for i in range(args.occlusion_rays):
    t = (i + .5) / args.occlusion_rays
    rays.append(Vector((sqrt(t) * cos(golden * i), sqrt(t) * sin(golden * i), sqrt(1 - t))))
REACH = .55


def openness(tree, p, n, ground):
    rotation = Vector((0, 0, 1)).rotation_difference(n).to_matrix()
    origin = p + n * .003
    total = 0.0
    for ray in rays:
        d = rotation @ ray
        hit = tree.ray_cast(origin, d, REACH)
        if hit[0] is not None:
            total += min(1.0, hit[3] / REACH) * .75
        elif ground and d.z < -.05:
            total += .55       # light sand reflects a good part of the light
        else:
            total += 1.0
    return total / len(rays)


def noise(p):
    return .5 + .25 * sin(9.1 * p.x + 3.7 * p.y) * cos(7.3 * p.y - 4.1 * p.z) + .25 * sin(17.0 * p.z + 11.0 * p.x - 6.0 * p.y)


# The wheels turn, so they only shade themselves; the body ignores them.
body = collision_tree({CHASSIS, *suspension})
turning_groups = {name for name, *_ in wheel_nodes}
trees = {group: collision_tree({group}) if group in turning_groups else body for group in nodes}
for group, material, o in objects:
    data = o.data
    normals = [Vector() for _ in data.vertices]
    for polygon in data.polygons:
        for i in polygon.vertices:
            normals[i] += polygon.normal * polygon.area
    values = []
    turning = group in turning_groups
    for v in data.vertices:
        p = centres[group] + v.co
        n = normals[v.index].normalized() if normals[v.index].length > 0 else Vector((0, 0, 1))
        light = openness(trees[group], p, n, not turning)
        if turning:
            distance = v.co.length
            dust = .35 + .30 * noise(v.co * 3)
            if material == RUBBER:
                dust = .55 + .35 * noise(v.co * 3) - (.30 if distance > centres[group].z * .97 else 0)
        else:
            low = max(0.0, min(1.0, (.95 - p.z) / .65))
            upward = max(0.0, n.z)
            dust = (.12 + .45 * low + .28 * upward * upward) * (.55 + .9 * noise(p))
        # Dust settles where the wind does not reach, never on bare edges.
        dust = max(0.0, min(1.0, dust * (1.15 - .45 * light)))
        values.append((.02 + .96 * min(1.0, light * 1.06), .03 + .94 * dust))
    layer = data.uv_layers.new(name='occlusion and dust')
    for loop in data.loops:
        layer.data[loop.index].uv = values[loop.vertex_index]

# --- Studio and renders ------------------------------------------------------------------
studio = bpy.data.collections.new('Studio (not exported)')
scene.collection.children.link(studio)


def studio_object(name, data):
    o = bpy.data.objects.new(name, data)
    studio.objects.link(o)
    return o


ground = bpy.data.meshes.new('floor')
ground.from_pydata([(-60, -60, -.004), (60, -60, -.004), (60, 60, -.004), (-60, 60, -.004)], [], [(0, 1, 2, 3)])
floor = bpy.data.materials.new('Studio floor')
floor.use_nodes = True
floor.node_tree.nodes.get('Principled BSDF').inputs['Base Color'].default_value = (.23, .25, .25, 1)
floor.node_tree.nodes.get('Principled BSDF').inputs['Roughness'].default_value = .75
ground.materials.append(floor)
studio_object('Studio floor', ground)
world = bpy.data.worlds.new('Studio neutral')
world.use_nodes = True
world.node_tree.nodes.get('Background').inputs[0].default_value = (.30, .32, .35, 1)
world.node_tree.nodes.get('Background').inputs[1].default_value = .5
scene.world = world


def look_at(o, towards):
    o.rotation_euler = (Vector(towards) - o.location).to_track_quat('-Z', 'Y').to_euler()


for name, position, energy, size, colour in [('Key', (3, -5, 6), 1800, 5, (1, .91, .8)), ('Fill', (-5, -1, 4), 1250, 4, (.80, .89, 1)),
                                             ('Rim', (1, 5, 5), 2000, 4, (1, .96, .85)), ('Nose', (0, -5, 2.5), 300, 3, (.92, .97, 1))]:
    light = bpy.data.lights.new(name, 'AREA')
    light.energy, light.shape, light.size, light.color = energy, 'DISK', size, colour
    o = studio_object(name, light)
    o.location = position
    look_at(o, (0, 0, .8))
cameras = {}
for name, position, towards, scale in [('front', (5.6, -7.2, 3.8), (0, -.17, .75), 4.9), ('rear', (-5.4, 6.9, 3.9), (0, 0, .92), 5.0),
                                       ('side', (-12, 0, 1.0), (0, 0, 1.0), 4.6), ('cabin', (-2.6, 1.9, 3.1), (-.05, -.45, .85), 1.9),
                                       ('preview', (5.6, -7.2, 3.8), (-.05, .06, .74), 4.1)]:
    camera = bpy.data.cameras.new(name)
    camera.type, camera.ortho_scale = 'ORTHO', scale
    cameras[name] = studio_object(name, camera)
    cameras[name].location = position
    look_at(cameras[name], towards)
scene.render.engine = 'CYCLES'
scene.cycles.samples = args.samples
scene.cycles.use_denoising = False   # not in every Blender build
scene.cycles.use_adaptive_sampling = True
scene.cycles.adaptive_threshold = .04
scene.cycles.max_bounces = 5
scene.render.image_settings.file_format = 'PNG'
scene.view_settings.view_transform = 'AgX'
scene.view_settings.look = 'AgX - Medium High Contrast'

# --- Export -----------------------------------------------------------------------------------
bpy.ops.object.select_all(action='DESELECT')
for o in asset.objects:
    o.select_set(True)
bpy.context.view_layer.objects.active = root
GLB = OUT / 'desert-buggy.glb'
bpy.ops.export_scene.gltf(filepath=str(GLB), export_format='GLB', use_selection=True, export_apply=True, export_yup=True,
                          export_materials='EXPORT', export_cameras=False, export_lights=False, export_animations=False,
                          export_image_format='AUTO')
lows, highs, triangles = [1e9] * 3, [-1e9] * 3, 0
for group, _, o in objects:
    o.data.calc_loop_triangles()
    triangles += len(o.data.loop_triangles)
    for v in o.data.vertices:
        p = centres[group] + v.co
        for axis, value in enumerate((p.x, p.z, -p.y)):
            lows[axis], highs[axis] = min(lows[axis], value), max(highs[axis], value)
metadata = {
    'asset': 'AOWIS Desert Buggy', 'units': 'metres', 'gltf_axes': '+Y up, +Z forward, +X right',
    'origin': 'ground plane at mid-wheelbase', 'wheelbase_m': 2 * layout.HALF_WHEELBASE, 'track_m': 2 * layout.HALF_TRACK,
    'wheel_nodes': [{'node': name, 'pivot_gltf_m': [round(c.x, 4), round(c.z, 4), round(-c.y, 4)], 'radius_nominal_m': radius,
                     'width_m': width, 'steering': front, 'driven': not front} for name, c, radius, width, front in wheel_nodes],
    'driver_seat_cushion_gltf_m': [-layout.SEAT_X, round(layout.CUSHION_TOP + layout.COCKPIT_U, 4), round(layout.SEAT_F + layout.COCKPIT_F, 4)],
    'driver_eye_gltf_m': [layout.EYE[0], layout.EYE[2], layout.EYE[1]],
    'verified_dimensions_width_height_length_m': [round(h - l, 4) for l, h in zip(lows, highs)],
    'verified_bounds_min_m': [round(v, 4) for v in lows], 'verified_bounds_max_m': [round(v, 4) for v in highs],
    'verified_triangles': triangles,
}
(OUT / 'metadata.json').write_text(json.dumps(metadata, indent=2) + '\n')
heavy = sorted(((len(o.data.loop_triangles), o.name) for _, _, o in objects), reverse=True)
print('EXPORTED', triangles, 'triangles', metadata['verified_dimensions_width_height_length_m'], heavy[:8], flush=True)

if not args.no_render:
    if args.driver:
        before = set(bpy.data.objects)
        bpy.ops.import_scene.gltf(filepath=args.driver)
        for o in set(bpy.data.objects) - before:
            for collection in list(o.users_collection):
                collection.objects.unlink(o)
            studio.objects.link(o)
    for name in (['front', 'rear', 'side', 'cabin'] if args.view == 'all' else [args.view]):
        scene.render.resolution_x, scene.render.resolution_y = (960, 800) if name == 'preview' else (1440, 1000)
        scene.camera = cameras[name]
        scene.render.filepath = str(OUT / f'{name}.png')
        bpy.ops.render.render(write_still=True)
