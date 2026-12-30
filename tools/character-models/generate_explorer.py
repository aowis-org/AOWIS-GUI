"""The player on foot: an explorer-scientist with bush hat, field vest and rucksack.

  blender -b -P generate_explorer.py -- --output explorer.glb [--render DIR]

An original figure, about 1.80 m without the hat: one skinned skeleton and the
clips 'idle', 'walk', 'run' and 'air'. Render picks and blends the clips; their
stride lengths (WALK, RUN below) must match map_globe_character.h there, or the
feet slide. The clips stay in place, Render moves the figure.
Positions are (right, forward, up) in metres.
"""
import argparse
import sys
from math import acos, atan2, cos, pi, radians, sin, sqrt
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Quaternion, Vector
from mathutils.bvhtree import BVHTree

parser = argparse.ArgumentParser()
parser.add_argument('--output', required=True)
parser.add_argument('--render', help='folder for studio pictures')
parser.add_argument('--samples', type=int, default=48)
args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:])

bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)
scene = bpy.context.scene
FPS = 60
scene.render.fps = FPS


def V(x, f, u):
    return Vector((x, -f, u))


# --- Skeleton: head (joint) of every bone at rest, arms slightly away from the body --------
JOINTS = {
    'hips': (None, (0, 0, .975)), 'spine': ('hips', (0, -.005, 1.10)), 'chest': ('spine', (0, -.015, 1.27)),
    'neck': ('chest', (0, -.020, 1.485)), 'head': ('neck', (0, .000, 1.575)),
}
for side, s in (('R', 1), ('L', -1)):
    JOINTS.update({
        f'upper_arm_{side}': ('chest', (s * .182, -.020, 1.425)), f'forearm_{side}': (f'upper_arm_{side}', (s * .292, -.030, 1.155)),
        f'hand_{side}': (f'forearm_{side}', (s * .382, .002, .915)),
        f'thigh_{side}': ('hips', (s * .092, .000, .930)), f'shin_{side}': (f'thigh_{side}', (s * .098, .010, .510)),
        f'foot_{side}': (f'shin_{side}', (s * .102, -.025, .095)), f'toe_{side}': (f'foot_{side}', (s * .108, .110, .028)),
    })
TIPS = {'head': (0, .01, 1.80), 'hand_R': (.425, .020, .80), 'hand_L': (-.425, .020, .80), 'toe_R': (.112, .190, .028), 'toe_L': (-.112, .190, .028)}
REST = {name: V(*p) for name, (_, p) in JOINTS.items()}
PARENT = {name: parent for name, (parent, _) in JOINTS.items()}
FOLLOW = {'hips': 'spine', 'spine': 'chest', 'chest': 'neck', 'neck': 'head'}
for side in 'RL':
    FOLLOW.update({f'upper_arm_{side}': f'forearm_{side}', f'forearm_{side}': f'hand_{side}', f'thigh_{side}': f'shin_{side}',
                   f'shin_{side}': f'foot_{side}', f'foot_{side}': f'toe_{side}'})


def bone_end(name):
    return REST[FOLLOW[name]] if name in FOLLOW else V(*TIPS[name])


# --- Materials: a ramp from shade to full colour, looked up with the baked openness ---------
def material(name, colour, roughness):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    size = 32
    image = bpy.data.images.new(name, size, 4)
    pixels = []
    for _ in range(4):
        for column in range(size):
            shade = .22 + .78 * (column / (size - 1)) ** 1.15
            for channel in colour:
                value = channel * shade
                pixels.append(12.92 * value if value <= .0031308 else 1.055 * value ** (1 / 2.4) - .055)
            pixels.append(1)
    image.pixels = pixels
    image.pack()
    shader = m.node_tree.nodes.get('Principled BSDF')
    texture = m.node_tree.nodes.new('ShaderNodeTexImage')
    texture.image = image
    m.node_tree.links.new(texture.outputs['Color'], shader.inputs['Base Color'])
    shader.inputs['Roughness'].default_value = roughness
    return m


SKIN = material('Skin, sunburnt', (.500, .245, .150), .6)
LIP = material('Lips', (.330, .115, .085), .6)
HAIR = material('Hair, greying brown', (.105, .072, .050), .9)
EYE = material('Eye', (.780, .770, .730), .2)
IRIS = material('Iris', (.045, .075, .070), .2)
SHIRT = material('Shirt, faded blue', (.215, .300, .350), .9)
VEST = material('Field vest, khaki', (.330, .240, .125), .9)
POCKET = material('Pockets and flaps, khaki', (.280, .200, .100), .9)
TROUSERS = material('Trousers, stone', (.245, .215, .165), .9)
LEATHER = material('Leather, brown', (.120, .052, .024), .55)
SOLE = material('Rubber soles', (.030, .026, .023), .8)
LACE = material('Laces', (.300, .240, .150), .9)
CANVAS = material('Rucksack canvas, olive', (.105, .120, .060), .9)
ROLL = material('Bedroll, rust red', (.265, .062, .034), .95)
BRASS = material('Brass', (.560, .370, .120), .35)
HAT = material('Hat canvas, sand', (.450, .365, .235), .9)
BAND = material('Hat band, dark green', (.040, .062, .038), .9)
SCARF = material('Neckerchief, ochre', (.480, .185, .030), .9)
PAPER = material('Map paper', (.640, .580, .440), .9)
GLASS_RIM = material('Spectacle rims', (.055, .040, .028), .4)
TIN = material('Enamelled tin', (.230, .255, .260), .4)
WATCH = material('Watch dial', (.560, .560, .520), .4)

parts = []      # (object, bones allowed to move it)


def ellipsoid(mesh, centre, radii, matrix=None, u=20, v=12):
    m = Matrix.Translation(centre) @ (matrix.to_4x4() if matrix else Matrix.Identity(4)) @ Matrix.Diagonal((*radii, 1))
    bmesh.ops.create_uvsphere(mesh, u_segments=u, v_segments=v, radius=1, matrix=m)


def limb(mesh, points, radii, flat=1.0, hint=(1, 0, 0), sides=18, steps=8):
    """Smooth tapered limb through the points; radii at those points."""
    path, sizes = [], []
    n = len(points)
    for i in range(n - 1):
        p0, p1, p2, p3 = points[max(0, i - 1)], points[i], points[i + 1], points[min(n - 1, i + 2)]
        for k in range(steps):
            t = k / steps
            path.append(.5 * ((2 * p1) + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (3 * p1 - p0 - 3 * p2 + p3) * t ** 3))
            blend = t * t * (3 - 2 * t)
            sizes.append(radii[i] + (radii[i + 1] - radii[i]) * blend)
    path.append(points[-1])
    sizes.append(radii[-1])
    rings, u = [], None
    for i, p in enumerate(path):
        d = (path[min(i + 1, len(path) - 1)] - path[max(0, i - 1)]).normalized()
        base = Vector(hint) if u is None else u
        u = (base - d * base.dot(d)).normalized()
        w = d.cross(u)
        rings.append([mesh.verts.new(p + sizes[i] * (cos(2 * pi * j / sides) * u + flat * sin(2 * pi * j / sides) * w)) for j in range(sides)])
    for a, b in zip(rings, rings[1:]):
        for j in range(sides):
            mesh.faces.new((a[j], a[(j + 1) % sides], b[(j + 1) % sides], b[j]))
    mesh.faces.new(rings[0][::-1])
    mesh.faces.new(rings[-1])
    for p, size in ((path[0], sizes[0]), (path[-1], sizes[-1])):
        ellipsoid(mesh, p, (size * .97,) * 3, u=16, v=10)


def grid(mesh, rows, closed=False):
    """Quads between rows of points."""
    made = [[mesh.verts.new(p) for p in row] for row in rows]
    for a, b in zip(made, made[1:]):
        count = len(a)
        for j in range(count if closed else count - 1):
            mesh.faces.new((a[j], a[(j + 1) % count], b[(j + 1) % count], b[j]))
    return made


def smooth(t):
    t = max(0.0, min(1.0, t))
    return t * t * (3 - 2 * t)


def even_rows(rows, times):
    for _ in range(times):
        before = [[p.copy() for p in row] for row in rows]
        for i, row in enumerate(before):
            for j, p in enumerate(row):
                near = [before[i][k] for k in (j - 1, j + 1) if 0 <= k < len(row)]
                if 0 < i < len(before) - 1 and 0 < j < len(row) - 1:
                    near += [before[i - 1][j], before[i + 1][j]]
                elif 0 < i < len(before) - 1:
                    near = [before[i - 1][j], before[i + 1][j]]
                if len(near) > 1:
                    rows[i][j] = p.lerp(sum(near, Vector()) / len(near), .5)


def add(name, mesh, mat, bones, fuse=None, smooth=6, wrinkle=0.0, ratio=1.0, thick=0.0, bevel=0.0):
    bmesh.ops.recalc_face_normals(mesh, faces=list(mesh.faces))
    data = bpy.data.meshes.new(name)
    mesh.to_mesh(data)
    mesh.free()
    o = bpy.data.objects.new(name, data)
    scene.collection.objects.link(o)
    bpy.context.view_layer.objects.active = o
    o.select_set(True)

    def modify(kind, **values):
        modifier = o.modifiers.new(kind, kind)
        for key, value in values.items():
            setattr(modifier, key, value)
        bpy.ops.object.modifier_apply(modifier=modifier.name)

    if thick:
        modify('SOLIDIFY', thickness=thick, offset=0)
    if bevel:
        modify('BEVEL', width=bevel, segments=2, limit_method='ANGLE')
    if fuse:
        modify('REMESH', mode='VOXEL', voxel_size=fuse)
        modify('SMOOTH', factor=.6, iterations=smooth)
    if wrinkle:
        for v, n in [(v, v.normal.copy()) for v in o.data.vertices]:
            p = v.co
            fold = sin(46 * p.z + 13 * p.y + 5 * sin(17 * p.x)) * sin(21 * p.y - 9 * p.x) + .5 * sin(71 * p.z - 31 * p.y + 19 * p.x)
            v.co = p + n * wrinkle * fold
    if ratio < 1:
        modify('DECIMATE', ratio=ratio)
    data = o.data
    data.materials.clear()
    data.materials.append(mat)
    for polygon in data.polygons:
        polygon.use_smooth = True
    data.use_auto_smooth = True
    data.auto_smooth_angle = radians(50)
    o.select_set(False)
    parts.append((o, [bones] if isinstance(bones, str) else bones))
    return o


def surface(objects):
    points, faces = [], []
    for o in objects:
        offset = len(points)
        points.extend(v.co.copy() for v in o.data.vertices)
        faces.extend([offset + i for i in p.vertices] for p in o.data.polygons)
    return BVHTree.FromPolygons(points, faces)


def box(mesh, centre, size, turn=None):
    """size along the turned x, y, z axes."""
    m = Matrix.Translation(centre) @ (turn.to_4x4() if turn else Matrix.Identity(4)) @ Matrix.Diagonal((*size, 1))
    bmesh.ops.create_cube(mesh, size=1, matrix=m)


def cushion(mesh, centre, size, turn=None, power=4.0, u=24, v=10):
    """Soft rounded box."""
    turn = turn or Matrix.Identity(3)

    def soft(x):
        return (abs(x) ** (2 / power)) * (1 if x >= 0 else -1)
    rows = []
    for i in range(v + 1):
        a = -pi / 2 + pi * min(max(i / v, .02), .98)
        rows.append([centre + turn @ Vector((size[0] / 2 * soft(cos(a)) * soft(cos(b)), size[1] / 2 * soft(cos(a)) * soft(sin(b)), size[2] / 2 * soft(sin(a))))
                     for b in [2 * pi * j / u for j in range(u)]])
    made = grid(mesh, rows, True)
    mesh.faces.new(made[0][::-1])
    mesh.faces.new(made[-1])


def ribbon(mesh, points, normals, width, thickness):
    """Strap through the points, lying on the surface with these normals."""
    rings = []
    for i, p in enumerate(points):
        d = (points[min(i + 1, len(points) - 1)] - points[max(0, i - 1)]).normalized()
        n = (normals[i] - d * normals[i].dot(d)).normalized()
        w = d.cross(n)
        rings.append([mesh.verts.new(p + w * a * width / 2 + n * b * thickness / 2) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))])
    for a, b in zip(rings, rings[1:]):
        for j in range(4):
            mesh.faces.new((a[j], a[(j + 1) % 4], b[(j + 1) % 4], b[j]))
    mesh.faces.new(rings[0][::-1])
    mesh.faces.new(rings[-1])


def tube(mesh, points, radius, sides=10, closed=False):
    rings, u = [], None
    count = len(points)
    for i, p in enumerate(points):
        after = points[(i + 1) % count] if closed else points[min(i + 1, count - 1)]
        before = points[i - 1] if closed else points[max(0, i - 1)]
        d = (after - before).normalized()
        base = u or (Vector((0, 0, 1)) if abs(d.z) < .9 else Vector((1, 0, 0)))
        u = (base - d * base.dot(d)).normalized()
        w = d.cross(u)
        rings.append([p + radius * (cos(2 * pi * j / sides) * u + sin(2 * pi * j / sides) * w) for j in range(sides)])
    made = grid(mesh, rings + ([rings[0]] if closed else []), True)
    if not closed:
        mesh.faces.new(made[0][::-1])
        mesh.faces.new(made[-1])


def frame(normal, up=(0, 0, 1)):
    """Turned axes with y along the normal and z upwards."""
    y = Vector(normal).normalized()
    x = y.cross(Vector(up)).normalized()
    return Matrix((x, y, x.cross(y))).transposed()


TORSO = ['hips', 'spine', 'chest']

# --- Shirt ----------------------------------------------------------------------------------
mesh = bmesh.new()
TORSO_LINE = [(V(0, .004, .955), .150), (V(0, .008, 1.06), .147), (V(0, .004, 1.20), .162), (V(0, -.006, 1.33), .174), (V(0, -.020, 1.42), .150), (V(0, -.018, 1.495), .064)]
limb(mesh, [p for p, _ in TORSO_LINE], [r for _, r in TORSO_LINE], flat=.70)
for s in (-1, 1):
    ellipsoid(mesh, V(s * .070, .066, 1.335), (.078, .045, .060))      # chest
    ellipsoid(mesh, V(s * .075, -.080, 1.350), (.080, .045, .085))     # shoulder blade
torso_only = mesh.copy()
for s, side in ((1, 'R'), (-1, 'L')):
    a, b, c = REST[f'upper_arm_{side}'], REST[f'forearm_{side}'], REST[f'hand_{side}']
    limb(mesh, [V(s * .060, -.020, 1.440), a, a.lerp(b, .35), a.lerp(b, .75), b, b.lerp(c, .16)], [.064, .062, .056, .050, .048, .046])
shirt = add('Shirt', mesh, SHIRT, TORSO + ['neck', 'upper_arm_R', 'upper_arm_L', 'forearm_R', 'forearm_L'], .0085, 5, .0018, .20)
helper = add('Torso helper', torso_only, SHIRT, 'chest', .0085, 5)
parts.pop()
torso_tree = surface([helper])
bpy.data.objects.remove(helper)


def on_torso(angle, u, out=0.0):
    """Point and normal on the shirt; angle 0 is the front, positive to the right."""
    axis = V(0, -.004, u)
    outwards = V(sin(angle), cos(angle), 0)
    hit, normal, _, _ = torso_tree.ray_cast(axis + outwards * .5, -outwards)
    if hit is None:
        hit, normal = axis + outwards * .05, outwards
    return hit + normal * out, normal


for s, side in ((1, 'R'), (-1, 'L')):
    a, b, c = REST[f'upper_arm_{side}'], REST[f'forearm_{side}'], REST[f'hand_{side}']
    d = (c - b).normalized()
    mesh = bmesh.new()          # rolled-up sleeve
    for k, (t, r) in enumerate(((.10, .0520), (.19, .0500))):
        u1 = d.cross(Vector((0, 1, 0))).normalized()
        w1 = d.cross(u1)
        rows = []
        for i in range(6):
            q = i / 5 * pi
            rows.append([b.lerp(c, t) + d * (.015 * -cos(q)) + (r + .006 * sin(q)) * (cos(2 * pi * j / 20) * u1 + sin(2 * pi * j / 20) * w1) for j in range(20)])
        grid(mesh, rows, True)
    add('Rolled sleeve', mesh, SHIRT, [f'forearm_{side}', f'upper_arm_{side}'], thick=.004)
# Collar points and button strip
for s in (-1, 1):
    mesh = bmesh.new()
    rows = []
    for i in range(7):
        t = i / 6
        row = []
        for j in range(17):
            a = pi * j / 16
            tip = max(0, 1 - j / 5) ** 1.5
            row.append(V(s * (.068 + .020 * t) * sin(a * .97 + .16), -.018 + (.062 + .024 * t) * cos(a * .97 + .16), 1.535 - .052 * t - .030 * t * tip - .010 * (1 - cos(a))))
        rows.append(row)
    grid(mesh, rows)
    add('Collar', mesh, SHIRT, ['chest', 'neck'], thick=.005)
mesh = bmesh.new()
for k in range(5):
    p, n = on_torso(0, 1.05 + .075 * k, .004)
    ellipsoid(mesh, p, (.006, .003, .006), u=12, v=8)
add('Shirt buttons', mesh, PAPER, TORSO)

# --- Neckerchief ------------------------------------------------------------------------------
mesh = bmesh.new()
points = [V(.073 * sin(q), -.014 + .074 * cos(q), 1.512 - .016 * cos(q)) for q in [2 * pi * j / 40 for j in range(40)]]
tube(mesh, points, .013, 12, True)
ellipsoid(mesh, V(.004, .066, 1.490), (.017, .014, .015))
limb(mesh, [V(.002, .070, 1.485), V(-.016, .088, 1.452), V(-.024, .094, 1.418)], [.008, .013, .005], flat=.45)
limb(mesh, [V(.006, .070, 1.485), V(.022, .087, 1.458), V(.034, .092, 1.430)], [.008, .012, .005], flat=.45)
add('Neckerchief', mesh, SCARF, ['chest', 'neck'], .0045, 3, .0010, .25)

# --- Field vest: open front, pockets ------------------------------------------------------------
mesh = bmesh.new()
rows = []
STEPS, LEVELS = 52, 16
for i in range(LEVELS + 1):
    row = []
    for j in range(STEPS + 1):
        t = i / LEVELS
        low = radians(16)
        a = low + (2 * pi - 2 * low) * j / STEPS
        sideways = abs(sin(a)) ** 3
        top = 1.425 - .125 * sideways
        bottom = .930 + .012 * cos(a)
        u = bottom + (top - bottom) * t
        # The front edges part towards the neck.
        spread = .10 + .34 * max(0, (u - 1.18) / .28) ** 1.4
        front = min(1, min(j, STEPS - j) / 7)
        a += (1 - front) * (spread - .10) * (1 if j < STEPS / 2 else -1)
        flare = .013 + (.024 + .024 * max(0, -cos(a))) * smooth((1.10 - u) / .12) + .0022 * sin(9 * a) * max(0, (1.12 - u) / .2)
        # Below the waist it hangs down from the widest point.
        p = on_torso(a, max(u, 1.045), flare)[0]
        p.z += min(0, u - 1.045)
        row.append(p)
    rows.append(row)
even_rows(rows, 8)
grid(mesh, rows)
vest = add('Vest', mesh, VEST, TORSO, thick=.006, smooth=2)
tree = surface([shirt])
for s in (-1, 1):               # over the shoulders
    mesh = bmesh.new()
    rows = []
    for i in range(15):
        f = .088 - .200 * i / 14
        row = []
        for j in range(8):
            x = .066 + (.050 + .042 * sin(pi * i / 14)) * j / 7
            hit = tree.ray_cast(V(s * x, f - .010, 1.62), Vector((0, 0, -1)))
            row.append(hit[0] + (hit[1] + Vector((0, 0, .4))).normalized() * .0135 if hit[0] else V(s * x, f, 1.40))
            row[-1].z = max(row[-1].z, 1.405)
        rows.append(row)
    even_rows(rows, 4)
    grid(mesh, rows)
    add('Vest shoulder', mesh, VEST, ['chest', f'upper_arm_{"R" if s > 0 else "L"}'], thick=.006)
for s in (-1, 1):
    for u, wide, high, deep, angle in ((1.035, .108, .105, .026, 48), (1.275, .082, .078, .016, 33)):
        p, n = on_torso(radians(s * angle), u, .020 + deep / 2)
        turn = frame(n)
        mesh = bmesh.new()
        cushion(mesh, p, (wide, deep, high), turn, 7)
        add('Vest pocket', mesh, POCKET, TORSO)
        mesh = bmesh.new()
        box(mesh, p + turn @ Vector((0, deep / 2 - .001, high * .33)), (wide * 1.05, .007, high * .40), turn)
        add('Pocket flap', mesh, VEST, TORSO, bevel=.003)
        mesh = bmesh.new()
        ellipsoid(mesh, p + turn @ Vector((0, deep / 2 + .004, high * .20)), (.006, .004, .006), turn, 12, 8)
        add('Pocket button', mesh, BRASS, TORSO)
# Pencils and a small notebook in the breast pockets
p, n = on_torso(radians(33), 1.322, .026)
turn = frame(n)
mesh = bmesh.new()
box(mesh, p + turn @ Vector((-.012, 0, .008)), (.046, .010, .050), turn)
add('Notebook', mesh, PAPER, TORSO, bevel=.002)
p, n = on_torso(radians(-33), 1.322, .026)
turn = frame(n)
for x, mat in ((-.016, SCARF), (.000, GLASS_RIM)):
    mesh = bmesh.new()
    tube(mesh, [p + turn @ Vector((x, 0, z)) for z in (-.02, .022, .026)], .0036, 8)
    add('Pencil', mesh, mat, TORSO)

# --- Trousers, belt ---------------------------------------------------------------------------
mesh = bmesh.new()
ellipsoid(mesh, V(0, -.012, .945), (.162, .124, .092))
limb(mesh, [V(0, .002, 1.005), V(0, .002, .955)], [.150, .156], flat=.74)
for s, side in ((1, 'R'), (-1, 'L')):
    a, b, c = REST[f'thigh_{side}'], REST[f'shin_{side}'], REST[f'foot_{side}']
    ellipsoid(mesh, V(s * .070, -.066, .925), (.078, .068, .085))
    limb(mesh, [a + V(0, 0, .02), a.lerp(b, .35), a.lerp(b, .75), b, b.lerp(c, .28) + V(0, -.012, 0), b.lerp(c, .62), b.lerp(c, .80)],
         [.086, .083, .070, .064, .064, .058, .064])
LEGS = ['hips', 'thigh_R', 'thigh_L', 'shin_R', 'shin_L']
trousers = add('Trousers', mesh, TROUSERS, LEGS, .0085, 5, .0022, .20)
for s, side in ((1, 'R'), (-1, 'L')):
    a, b = REST[f'thigh_{side}'], REST[f'shin_{side}']
    p = a.lerp(b, .56) + V(s * .083, -.004, 0)
    turn = frame(V(s, 0, .06))
    mesh = bmesh.new()
    cushion(mesh, p, (.120, .034, .145), turn, 7)
    add('Leg pocket', mesh, POCKET, f'thigh_{side}')
    mesh = bmesh.new()
    box(mesh, p + turn @ Vector((0, .0155, .044)), (.124, .008, .056), turn)
    add('Leg pocket flap', mesh, POCKET, f'thigh_{side}', bevel=.003)
    mesh = bmesh.new()
    for x in (-.036, .036):
        ellipsoid(mesh, p + turn @ Vector((x, .021, .032)), (.006, .004, .006), turn, 12, 8)
    add('Leg pocket buttons', mesh, BRASS, f'thigh_{side}')
hip_tree = surface([trousers, shirt])
points, normals = [], []
for j in range(65):
    q = 2 * pi * j / 64
    out = V(sin(q), cos(q), 0)
    hit = hip_tree.ray_cast(V(0, 0, .992) + out * .5, -out)
    points.append(hit[0] + out * .004)
    normals.append(out)
mesh = bmesh.new()
ribbon(mesh, points, normals, .036, .005)
add('Belt', mesh, LEATHER, ['hips', 'spine'])
mesh = bmesh.new()
box(mesh, points[0] + V(0, .005, 0), (.050, .006, .044))
add('Belt buckle', mesh, BRASS, ['hips', 'spine'], bevel=.002)

# --- Boots ------------------------------------------------------------------------------------
for s, side in ((1, 'R'), (-1, 'L')):
    ankle, knee, ball, tip = REST[f'foot_{side}'], REST[f'shin_{side}'], REST[f'toe_{side}'], V(*TIPS[f'toe_{side}'])
    boot = [f'foot_{side}', f'toe_{side}', f'shin_{side}']
    heel = V(s * .102, -.052, .050)
    mesh = bmesh.new()
    limb(mesh, [ankle.lerp(knee, .30), ankle.lerp(knee, .14), ankle + V(0, .012, -.012), V(s * .105, .060, .060), V(s * .108, .118, .050), V(s * .110, .162, .044)],
         [.056, .051, .050, .046, .045, .036])
    ellipsoid(mesh, heel, (.037, .042, .040))
    add('Boot', mesh, LEATHER, boot, .006, 4, 0, .22)
    mesh = bmesh.new()
    rows = []
    outline = [(-.096, .016), (-.088, .028), (-.055, .034), (.000, .031), (.060, .039), (.115, .0435), (.160, .038), (.186, .025), (.196, .010)]
    for f, wide in outline:
        base = V(s * (.102 + .010 * max(0, min(1, (f + .05) / .15))), f, 0)
        low = .010 if -.030 < f < .040 else 0.0
        toe = .010 * max(0, (f - .13) / .07) ** 2
        rows.append([base + Vector((x * wide, 0, u)) for x, u in ((-.94, low + toe), (.94, low + toe), (1, .030 + toe), (-1, .030 + toe))])
    made = grid(mesh, rows, True)
    mesh.faces.new(made[0][::-1])
    mesh.faces.new(made[-1])
    add('Boot sole', mesh, SOLE, [f'foot_{side}', f'toe_{side}'], bevel=.003)
    boot_tree = surface([parts[-2][0]])
    mesh = bmesh.new()
    for k in range(7):
        t = k / 6
        middle = V(s * .104, .088 - .066 * t, .095 + .012 * t) if k < 4 else V(s * .102, .052, .112 + .024 * (k - 3))
        for cross in (-1, 1):
            row = []
            for j in range(7):
                x = (j / 6 - .5) * .050
                start = middle + V(x, .10, .10)
                goal = middle + V(x, 0, cross * (j / 6 - .5) * .016)
                hit = boot_tree.ray_cast(start, (goal - start).normalized())
                if hit[0]:
                    row.append(hit[0] + hit[1] * .0022)
            if len(row) > 2:
                tube(mesh, row, .0023, 6)
    add('Laces', mesh, LACE, boot)

# --- Arms and hands -----------------------------------------------------------------------------
for s, side in ((1, 'R'), (-1, 'L')):
    b, c, end = REST[f'forearm_{side}'], REST[f'hand_{side}'], V(*TIPS[f'hand_{side}'])
    d = (end - c).normalized()
    palm = V(-s, 0, 0)                       # palms face the thighs
    palm = (palm - d * palm.dot(d)).normalized()
    front = d.cross(palm)
    if front.y > 0:
        front = -front
    mesh = bmesh.new()
    limb(mesh, [b.lerp(c, .02), b.lerp(c, .30), b.lerp(c, .72), c, c + d * .022], [.043, .043, .031, .0265, .028], flat=.92)
    limb(mesh, [c + d * .012, c + d * .050, c + d * .088], [.029, .037, .036], flat=.46, hint=front)
    for k in range(4):
        root = c + d * (.092 - .004 * abs(k - 1.2)) + front * (.027 - .018 * k)
        length = (.072, .080, .074, .058)[k]
        bend = palm * (.10 + .05 * k)
        limb(mesh, [root - d * .010, root + (d + bend * .7) * length * .38, root + (d + bend * 2.6) * length * .68, root + (d * .93 + bend * 4.2) * length * .92],
             [.0098, .0094, .0084, .0068], sides=14, steps=6)
    limb(mesh, [c + d * .022 + front * .020 + palm * .006, c + d * .050 + front * .042 + palm * .018, c + d * .082 + front * .046 + palm * .026], [.0135, .0118, .0085], sides=14, steps=6)
    add('Forearm and hand', mesh, SKIN, [f'forearm_{side}', f'hand_{side}'], .0042, 3, 0, .19)
c, b = REST['hand_L'], REST['forearm_L']
d = (c - b).normalized()
u1 = d.cross(Vector((0, 1, 0))).normalized()
w1 = d.cross(u1)
mesh = bmesh.new()
middle = c - d * .024
points = [middle + .0300 * (cos(q) * u1 + sin(q) * w1) for q in [2 * pi * j / 32 for j in range(33)]]
ribbon(mesh, points, [(p - middle).normalized() for p in points], .018, .004)
add('Watch strap', mesh, LEATHER, 'forearm_L')
out = V(-1, 0, 0)
out = (out - d * out.dot(d)).normalized()
for r, h, mat in ((.0185, .0320, BRASS), (.0150, .0385, WATCH)):
    mesh = bmesh.new()
    bmesh.ops.create_cone(mesh, cap_ends=True, segments=24, radius1=r, radius2=r, depth=.010,
                          matrix=Matrix.Translation(middle + out * h) @ out.to_track_quat('Z', 'Y').to_matrix().to_4x4())
    add('Watch', mesh, mat, 'forearm_L')

# --- Head ------------------------------------------------------------------------------------
def H(x, f, u):
    """From the middle of the head, between the ears at eye level."""
    return V(x, .012 + f, 1.672 + u)


mesh = bmesh.new()
ellipsoid(mesh, H(0, -.010, .036), (.076, .094, .084))                # skull
ellipsoid(mesh, H(0, .028, -.012), (.064, .060, .072))                # face
ellipsoid(mesh, H(0, .034, -.062), (.050, .048, .040))                # jaw
ellipsoid(mesh, H(0, .066, -.088), (.024, .020, .018))                # chin
limb(mesh, [H(-.040, .064, .024), H(0, .080, .026), H(.040, .064, .024)], [.011, .013, .011])       # brow
for s in (-1, 1):
    ellipsoid(mesh, H(s * .040, .054, -.024), (.023, .021, .017))     # cheekbone
    limb(mesh, [H(s * .056, -.004, -.055), H(s * .040, .046, -.080)], [.019, .017])                 # jaw line
    ellipsoid(mesh, H(s * .0125, .091, -.029), (.0082, .0085, .0070), u=16, v=10)                   # nostril
limb(mesh, [H(0, .080, .012), H(0, .092, -.008), H(0, .1025, -.024)], [.0088, .0092, .0112])        # nose
limb(mesh, [V(0, -.022, 1.47), H(0, -.020, -.090), H(0, -.010, -.040)], [.060, .056, .056])         # neck
head = add('Head', mesh, SKIN, ['chest', 'neck', 'head'], .0042, 3, 0, .26)
for s in (-1, 1):
    mesh = bmesh.new()
    turn = Matrix.Rotation(-s * .32, 3, 'Z') @ Matrix.Rotation(.12, 3, 'X')
    ellipsoid(mesh, H(s * .080, -.008, .000), (.005, .0145, .0255), turn)
    ring = [H(s * .083, -.010, .002) + turn @ Vector((s * .003, .0140 * cos(q), .0245 * sin(q))) for q in [2 * pi * j / 20 for j in range(20)]]
    tube(mesh, ring, .0042, 8, True)
    add('Ear', mesh, SKIN, 'head', .0028, 2, 0, .5)
    centre = H(s * .0315, .0655, .0045)
    mesh = bmesh.new()
    ellipsoid(mesh, centre, (.0125, .0125, .0125))
    add('Eyeball', mesh, EYE, 'head')
    mesh = bmesh.new()
    ellipsoid(mesh, centre + V(0, .0088, -.0005), (.0056, .0046, .0056), u=16, v=10)
    add('Iris', mesh, IRIS, 'head')
    for up, open_angle in ((1, 28), (-1, 24)):       # eyelids
        mesh = bmesh.new()
        rows = []
        for i in range(7):
            e = radians(open_angle + (88 - open_angle) * i / 6) * up
            rows.append([centre + .0142 * V(sin(a) * cos(e), cos(a) * cos(e), sin(e)) for a in [radians(-78 + 156 * j / 14) for j in range(15)]])
        grid(mesh, rows)
        add('Eyelid', mesh, SKIN, 'head', thick=.0016)
    mesh = bmesh.new()
    limb(mesh, [H(s * .014, .0865, .026), H(s * .032, .0830, .033), H(s * .050, .0660, .026)], [.0040, .0050, .0028], flat=.7)
    add('Eyebrow', mesh, HAIR, 'head', .0022, 1, .0006, .6)
face = surface([head])


def on_face(a, u, out):
    """a: angle from the front, u: height; the point just off the skin."""
    axis = H(0, .0, u)
    outwards = V(sin(a), cos(a), 0)
    hit = face.ray_cast(axis + outwards * .25, -outwards)
    return (hit[0] if hit[0] else axis + outwards * .06) + outwards * out


# Trimmed beard: thick at the chin, thin along the jaw, with moustache.
mesh = bmesh.new()
rows = []
for i in range(11):
    t = i / 10
    row = []
    for j in range(37):
        a = radians(-104 + 208 * j / 36)
        side = abs(a) / radians(104)
        top = -.052 + .058 * side ** 1.6 + .000
        bottom = -.112 + .062 * side ** 2.0
        u = top + (bottom - top) * t
        edge = min(1, min(t, 1 - t) * 5)
        row.append(on_face(a, u, -.002 + edge * (.0125 - .0075 * side) + .0014 * sin(61 * a + 7 * sin(230 * u)) * edge))
    rows.append(row)
grid(mesh, rows)
add('Beard', mesh, HAIR, 'head', thick=.003)
for s in (-1, 1):
    mesh = bmesh.new()
    limb(mesh, [H(s * .002, .0985, -.0425), H(s * .015, .0945, -.0465), H(s * .030, .0790, -.0570)], [.0062, .0070, .0035], flat=.8)
    add('Moustache', mesh, HAIR, 'head', .0024, 1, .0006, .6)
mesh = bmesh.new()
limb(mesh, [H(-.017, .0835, -.0570), H(0, .0915, -.0575), H(.017, .0835, -.0570)], [.0026, .0048, .0026], flat=1.1)
add('Lips', mesh, LIP, 'head')
# Hair below the hat
mesh = bmesh.new()
rows = []
for i in range(10):
    t = i / 9
    row = []
    for j in range(41):
        a = radians(62 + 236 * j / 40)
        back = 1 - abs(j / 20 - 1)
        bottom = .000 - .072 * min(1, back * 2.2) ** 1.5
        if back < .10:
            bottom = -.012
        u = .070 + (bottom - .070) * t
        ear = max(0, 1 - abs(abs(a - pi) - radians(84)) / radians(13)) * max(0, 1 - abs(u) / .035)
        row.append(on_face(a, u, .0085 - .0070 * t ** 6 + .0016 * sin(47 * a + 5 * sin(90 * u)) - .012 * ear))
    rows.append(row)
grid(mesh, rows)
add('Hair', mesh, HAIR, 'head', thick=.003)
# Round spectacles
for s in (-1, 1):
    mesh = bmesh.new()
    lens = H(s * .0325, .0895, .002)
    turn = Matrix.Rotation(s * .16, 3, 'Z')
    tube(mesh, [lens + turn @ V(.0195 * cos(q), 0, .0190 * sin(q)) for q in [2 * pi * j / 28 for j in range(28)]], .0016, 8, True)
    tube(mesh, [lens + turn @ V(s * .0195, 0, .004), H(s * .0700, .060, .007), H(s * .0800, .000, .008), H(s * .0800, -.016, -.002)], .0015, 8)
    if s > 0:
        tube(mesh, [H(-.0135, .0925, .006), H(0, .0975, .0085), H(.0135, .0925, .006)], .0016, 8)
    add('Spectacles', mesh, GLASS_RIM, 'head')

# --- Bush hat -----------------------------------------------------------------------------------
def hat(a, r, u):
    """Oval ring point; the hat sits tilted slightly forward."""
    turn = Matrix.Rotation(radians(4), 3, 'X')
    return H(0, -.006, .062) + turn @ V(r * .90 * sin(a), r * 1.06 * cos(a), u)


mesh = bmesh.new()
ANGLES = [2 * pi * j / 52 for j in range(52)]


def brim(a, r):
    t = max(0, (r - .094) / .085)
    return .004 - .012 * t ** 1.4 - .012 * t * t * cos(a) ** 2 + .017 * t ** 2 * sin(a) ** 2 + .0020 * t * sin(5 * a + .8)


rows = [[hat(a, r, brim(a, r)) for a in ANGLES] for r in (.179, .176, .160, .140, .120, .102, .094)]
for t, r, u in ((0, .0925, .020), (0, .0910, .045), (.2, .0885, .070), (.6, .0840, .088), (1, .0720, .099), (1, .050, .1035), (1, .026, .1030), (1, .004, .1025)):
    rows.append([hat(a, r, u - .011 * t * max(0, 1 - abs(r * sin(a)) / .040) ** 2 * (1 if r > .003 else 1)) for a in ANGLES])
made = grid(mesh, rows, True)
mesh.faces.new(made[-1])
add('Hat', mesh, HAT, 'head', thick=.0045, wrinkle=0)
for r, u in ((.1755, None), (.166, None)):
    mesh = bmesh.new()          # stitching
    tube(mesh, [hat(a, r, brim(a, r) + .0030) for a in ANGLES], .0011, 5, True)
    add('Hat seam', mesh, POCKET, 'head')
mesh = bmesh.new()
rows = [[hat(a, .0955 - .0012 * abs(k - 1), .010 + .012 * k) for a in ANGLES] for k in range(3)]
grid(mesh, rows, True)
add('Hat band', mesh, BAND, 'head', thick=.004)
mesh = bmesh.new()
limb(mesh, [hat(radians(68), .099, .012), hat(radians(74), .101, .045), hat(radians(84), .097, .092)], [.003, .010, .002], flat=.25, hint=(0, 1, 0))
add('Hat feather', mesh, PAPER, 'head')

# --- Rucksack -----------------------------------------------------------------------------------
PACK = 'chest'
mesh = bmesh.new()
cushion(mesh, V(0, -.222, 1.235), (.290, .165, .400), None, 5, 40, 26)
add('Rucksack', mesh, CANVAS, PACK, .009, 2, .0022, .28)
mesh = bmesh.new()
cushion(mesh, V(0, -.226, 1.405), (.306, .186, .095), Matrix.Rotation(radians(-6), 3, 'X'), 5, 40, 18)
add('Rucksack lid', mesh, CANVAS, PACK)
mesh = bmesh.new()
cushion(mesh, V(0, -.315, 1.160), (.200, .070, .190), None, 6)
add('Rucksack pocket', mesh, CANVAS, PACK)
mesh = bmesh.new()
box(mesh, V(0, -.351, 1.215), (.210, .007, .075), Matrix.Rotation(radians(4), 3, 'X'))
add('Rucksack pocket flap', mesh, CANVAS, PACK, bevel=.003)
for s in (-1, 1):
    mesh = bmesh.new()
    cushion(mesh, V(s * .160, -.222, 1.130), (.052, .110, .165), None, 6)
    add('Rucksack side pocket', mesh, CANVAS, PACK)
    mesh = bmesh.new()          # lid straps
    ribbon(mesh, [V(s * .070, -.300, 1.452), V(s * .070, -.3215, 1.425), V(s * .070, -.3255, 1.380), V(s * .070, -.3120, 1.330), V(s * .070, -.3155, 1.285)],
           [V(0, -.4, 1), V(0, -1, .5), V(0, -1, 0), V(0, -1, 0), V(0, -1, 0)], .020, .004)
    ribbon(mesh, [V(s * .055, -.356, 1.245), V(s * .055, -.3575, 1.205), V(s * .055, -.3560, 1.155)], [V(0, -1, 0)] * 3, .016, .004)
    add('Rucksack straps', mesh, LEATHER, PACK)
    mesh = bmesh.new()
    box(mesh, V(s * .070, -.318, 1.318), (.027, .006, .022))
    box(mesh, V(s * .055, -.360, 1.178), (.022, .006, .018))
    add('Rucksack buckles', mesh, BRASS, PACK, bevel=.0015)
    # Shoulder strap over the vest
    cover = surface([o for o, _ in parts if o.name.startswith(('Vest', 'Shirt'))])
    points, normals = [], []
    line = [(.105, -.142, 1.380), (.108, -.095, 1.480), (.110, -.030, 1.520), (.112, .040, 1.500), (.118, .110, 1.420), (.126, .140, 1.340), (.140, .125, 1.240), (.165, .060, 1.160), (.172, -.040, 1.110), (.150, -.140, 1.080)]
    dense = []
    for i in range(len(line) - 1):
        for k in range(6):
            dense.append(V(*line[i]).lerp(V(*line[i + 1]), k / 6))
    dense.append(V(*line[-1]))
    for p in dense:
        q = Vector((p.x * s, p.y, p.z))
        core = V(s * .075, -.010, min(q.z, 1.39))
        hit = cover.ray_cast(core + (q - core).normalized() * .4, (core - q).normalized())
        n = (q - core).normalized()
        points.append((hit[0] + n * .007) if hit[0] else q)
        normals.append(n)
    for _ in range(3):
        points = [points[0]] + [(a + 2 * b + c) / 4 for a, b, c in zip(points, points[1:], points[2:])] + [points[-1]]
    mesh = bmesh.new()
    ribbon(mesh, points, normals, .040, .008)
    add('Shoulder strap', mesh, LEATHER, ['chest', 'spine'])
# Bedroll across the top, map tube at the side, tin cup
mesh = bmesh.new()
axis = V(0, -.232, 1.502)
rows = []
for x, r in ((-.205, .002), (-.205, .048), (-.198, .054), (-.120, .0555), (-.105, .0500), (-.090, .0560), (0, .0570), (.090, .0560), (.105, .0500), (.120, .0555), (.198, .054), (.205, .048), (.205, .002)):
    rows.append([axis + V(x, r * cos(q), r * sin(q)) for q in [2 * pi * j / 32 for j in range(32)]])
grid(mesh, rows, True)
add('Bedroll', mesh, ROLL, PACK)
for s in (-1, 1):
    mesh = bmesh.new()
    points = [axis + V(s * .105, .0535 * cos(q), .0535 * sin(q)) for q in [2 * pi * j / 32 for j in range(33)]]
    ribbon(mesh, points, [(p - axis - V(s * .105, 0, 0)).normalized() for p in points], .020, .004)
    add('Bedroll strap', mesh, LEATHER, PACK)
    mesh = bmesh.new()          # the roll's spiral
    spiral = [axis + V(s * .2055, (.006 + .0065 * q) * cos(q), (.006 + .0065 * q) * sin(q)) for q in [k * .28 for k in range(24)]]
    tube(mesh, spiral, .0017, 6)
    add('Bedroll end', mesh, SOLE, PACK)
low, high = V(.166, -.305, 1.060), V(.166, -.285, 1.545)
mesh = bmesh.new()
tube(mesh, [low, low.lerp(high, .5), high], .026, 20)
add('Map tube', mesh, LEATHER, PACK)
mesh = bmesh.new()
for t in (0.0, .955):
    tube(mesh, [low.lerp(high, t), low.lerp(high, t + .045)], .0285, 20)
add('Map tube caps', mesh, BRASS, PACK)
mesh = bmesh.new()
cup = V(-.128, -.338, 1.050)
bmesh.ops.create_cone(mesh, cap_ends=True, segments=28, radius1=.034, radius2=.037, depth=.062, matrix=Matrix.Translation(cup + V(-.018, 0, 0)))
tube(mesh, [cup + V(-.018, .036 + .018 * sin(q), .020 * cos(q)) for q in [pi * k / 10 for k in range(11)]], .0035, 8)
add('Tin cup', mesh, TIN, PACK)

# --- Skin weights ------------------------------------------------------------------------------
GIRTH = {'hips': .15, 'spine': .15, 'chest': .16, 'neck': .06, 'head': .09, 'upper_arm': .060, 'forearm': .045, 'hand': .035, 'thigh': .085, 'shin': .060, 'foot': .045, 'toe': .040}


def distance(p, a, b):
    d = b - a
    t = max(0.0, min(1.0, (p - a).dot(d) / d.length_squared))
    return (p - a - d * t).length


for o, bones in parts:
    groups = {name: o.vertex_groups.new(name=name) for name in bones}
    for v in o.data.vertices:
        if len(bones) == 1:
            groups[bones[0]].add([v.index], 1.0, 'REPLACE')
            continue
        weights = {}
        for name in bones:
            kind = name[:-2] if name[-2:] in ('_R', '_L') else name
            if name.endswith('_R') and v.co.x < -.012 or name.endswith('_L') and v.co.x > .012:
                continue
            end = bone_end(name)
            weights[name] = 1 / (distance(v.co, REST[name], end) / GIRTH[kind] + .12) ** 7
        # Boots stay stiff above the ball of the foot.
        total = sum(weights.values())
        best = sorted(((w / total, name) for name, w in weights.items()), reverse=True)[:4]
        best = [(w, name) for w, name in best if w > .015]
        total = sum(w for w, _ in best)
        for w, name in best:
            groups[name].add([v.index], w / total, 'REPLACE')

# --- Baked openness ------------------------------------------------------------------------------
tree = surface([o for o, _ in parts])
golden, count = pi * (3 - sqrt(5)), 40
rays = [Vector((sqrt((i + .5) / count) * cos(golden * i), sqrt((i + .5) / count) * sin(golden * i), sqrt(1 - (i + .5) / count))) for i in range(count)]
triangles, census = 0, {}
for o, _ in parts:
    data = o.data
    normals = [Vector() for _ in data.vertices]
    for polygon in data.polygons:
        for i in polygon.vertices:
            normals[i] += polygon.normal * polygon.area
    values = []
    for v in data.vertices:
        n = normals[v.index].normalized() if normals[v.index].length > 0 else Vector((0, 0, 1))
        turn = Vector((0, 0, 1)).rotation_difference(n).to_matrix()
        light = 0.0
        for ray in rays:
            hit = tree.ray_cast(v.co + n * .002, turn @ ray, .30)
            light += 1.0 if hit[0] is None else min(1.0, hit[3] / .30) * .75
        light = light / count * (1 - .16 * max(0.0, -n.z))
        values.append((.02 + .96 * min(1.0, light * 1.06), .5))
    layer = data.uv_layers.new(name='occlusion')
    for loop in data.loops:
        layer.data[loop.index].uv = values[loop.vertex_index]
    data.calc_loop_triangles()
    triangles += len(data.loop_triangles)
    census[o.data.materials[0].name + ' / ' + o.name.split('.')[0]] = census.get(o.data.materials[0].name + ' / ' + o.name.split('.')[0], 0) + len(data.loop_triangles)

# --- Armature -------------------------------------------------------------------------------------
armature = bpy.data.armatures.new('explorer')
rig = bpy.data.objects.new('explorer', armature)
scene.collection.objects.link(rig)
bpy.context.view_layer.objects.active = rig
bpy.ops.object.mode_set(mode='EDIT')
for name in JOINTS:
    bone = armature.edit_bones.new(name)
    # All bones point up: turning them is then the same for every one.
    bone.head, bone.tail, bone.roll = REST[name], REST[name] + Vector((0, 0, .08)), 0
    if PARENT[name]:
        bone.parent = armature.edit_bones[PARENT[name]]
bpy.ops.object.mode_set(mode='OBJECT')
by_material = {}
for o, _ in parts:
    by_material.setdefault(o.data.materials[0].name, []).append(o)
body = []
bpy.ops.object.select_all(action='DESELECT')
for name, group in by_material.items():
    for o in group:
        o.select_set(True)
    bpy.context.view_layer.objects.active = group[0]
    if len(group) > 1:
        bpy.ops.object.join()
    group[0].name = name
    group[0].parent = rig
    modifier = group[0].modifiers.new('Skeleton', 'ARMATURE')
    modifier.object = rig
    group[0].select_set(False)
    body.append(group[0])

# --- Clips -----------------------------------------------------------------------------------------
# Every pose gives a turn in the figure's axes per bone, relative to its parent.
# Turning about +x by a positive angle moves a hanging limb forwards.
WALK = {'stride': 1.54, 'speed': 2.2, 'stance': .56}
RUN = {'stride': 3.50, 'speed': 7.0, 'stance': .22}


def turn(x=0.0, y=0.0, z=0.0):
    """Degrees: x swings forwards, y leans to the right, z turns to the right."""
    return Matrix.Rotation(radians(z), 3, 'Z') @ Matrix.Rotation(radians(y), 3, 'Y') @ Matrix.Rotation(radians(-x), 3, 'X')


# With forward = -Y: a positive swing carries a point below the joint to -Y.
assert (turn(x=30) @ Vector((0, 0, -1))).y < 0 and (turn(y=30) @ Vector((0, 0, 1))).x > 0 and (turn(z=30) @ V(0, 1, 0)).x > 0


class Pose:
    def __init__(self):
        self.world, self.at = {}, {}

    def set(self, name, relative, position=None):
        parent = PARENT[name]
        self.world[name] = (self.world[parent] @ relative) if parent else relative
        self.at[name] = position if position is not None else self.at[parent] + self.world[parent] @ (REST[name] - REST[parent])

    def aim(self, name, world, child):
        self.world[name] = world
        parent = PARENT[name]
        self.at[name] = self.at[parent] + self.world[parent] @ (REST[name] - REST[parent])

    def leg(self, side, ankle, foot):
        """Two-bone reach to the ankle, knee forwards; foot is its pitch, toes up positive."""
        thigh, shin, foot_name = f'thigh_{side}', f'shin_{side}', f'foot_{side}'
        hip = self.at['hips'] + self.world['hips'] @ (REST[thigh] - REST['hips'])
        a, b = (REST[shin] - REST[thigh]).length, (REST[foot_name] - REST[shin]).length
        reach = ankle - hip
        limit = (a + b) * .997
        self.stretch = max(getattr(self, 'stretch', 0), reach.length - limit)
        length = min(reach.length, limit)
        d = reach.normalized()
        pole = V((.06 if side == 'R' else -.06), 1, 0)
        pole = (pole - d * pole.dot(d)).normalized()
        k = acos(max(-1, min(1, (a * a + length * length - b * b) / (2 * a * length))))
        knee = hip + (d * cos(k) + pole * sin(k)) * a

        def aligned(start, end, rest_start, rest_end):
            y = (end - start).normalized()
            x = (Vector((1, 0, 0)) - y * y.x).normalized()
            now = Matrix((x, y, x.cross(y))).transposed()
            y = (rest_end - rest_start).normalized()
            x = (Vector((1, 0, 0)) - y * y.x).normalized()
            return now @ Matrix((x, y, x.cross(y))).transposed().inverted()
        self.aim(thigh, aligned(hip, knee, REST[thigh], REST[shin]), shin)
        self.aim(shin, aligned(knee, hip + d * length, REST[shin], REST[foot_name]), foot_name)
        self.aim(foot_name, turn(x=foot), None)


BALL = {side: REST[f'toe_{side}'] - REST[f'foot_{side}'] for side in 'RL'}
HEEL = {side: V((.102 if side == 'R' else -.102), -.085, .0) - REST[f'foot_{side}'] for side in 'RL'}


def gait(kind, phase):
    """Pose at phase 0..1; the right heel lands at 0, the left at .5."""
    run = kind is RUN
    pose = Pose()
    pose.stretch = 0
    stance, stride = kind['stance'], kind['stride']
    beat = 4 * pi * phase
    sway = 2 * pi * phase
    if run:
        height = .912 + .032 * -cos(beat - 2 * pi * stance)        # highest in flight, lowest at mid-stance
        hips = V(.010 * cos(sway - pi * stance), .0, height)
        pose.set('hips', turn(x=-12, y=2.5 * cos(sway - pi * stance), z=-9 * cos(sway)), hips)
        pose.set('spine', turn(x=-3, z=7 * cos(sway)))
        pose.set('chest', turn(x=-3, z=9 * cos(sway)))
        pose.set('neck', turn(x=7, z=-3 * cos(sway)))
        pose.set('head', turn(x=8, z=-4 * cos(sway)))
    else:
        height = .946 + .016 * -cos(beat - .25)
        hips = V(.020 * sin(sway + .5), .0, height)
        pose.set('hips', turn(x=-2, y=2.5 * sin(sway + .3), z=-7 * cos(sway)), hips)
        pose.set('spine', turn(x=-1, y=-1.5 * sin(sway + .3), z=5 * cos(sway)))
        pose.set('chest', turn(x=-2, y=-1.5 * sin(sway + .3), z=7 * cos(sway)))
        pose.set('neck', turn(x=2, z=-2 * cos(sway)))
        pose.set('head', turn(x=2 + 1.0 * cos(beat), y=.5 * sin(sway), z=-3 * cos(sway)))
    for side, s, offset in (('R', 1, 0.0), ('L', -1, .5)):
        t = (phase + offset) % 1.0
        travel = stance * stride
        ahead = travel * (.45 if run else .50)                     # ankle over the ground when the foot lies flat
        narrow = .055 if run else .085
        base = V(s * narrow, 0, REST['foot_R'].z)

        def planted(q):
            """Foot on the ground, q = 0..1 through the stance; sliding back evenly."""
            f = ahead - travel * q
            if run:
                strike, release, push = -4 * (1 - smooth(q / .18)), smooth((q - .35) / .65), 66
            else:
                strike, release, push = 20 * (1 - smooth(q / .20)), smooth((q - .48) / .52), 62
            pitch = strike - push * release
            pivot = HEEL[side] if pitch > 0 else BALL[side]
            pivot = Vector((0, pivot.y, pivot.z))
            ankle = base + V(0, f, 0) + pivot - turn(x=pitch) @ pivot
            return ankle, pitch
        if t < stance:
            ankle, pitch = planted(t / stance)
            toe = max(0.0, -pitch)
        else:
            q = (t - stance) / (1 - stance)
            start, p0 = planted(1.0)
            end, p1 = planted(0.0)
            # Leaves and meets the ground at the ground's own speed.
            slope = -travel * (1 - stance) / stance
            h00, h10, h01, h11 = 2 * q ** 3 - 3 * q * q + 1, q ** 3 - 2 * q * q + q, -2 * q ** 3 + 3 * q * q, q ** 3 - q * q
            f = h00 * -start.y + h10 * slope + h01 * -end.y + h11 * slope
            lift = (.34 if run else .055) * sin(pi * min(1, q * 1.05)) ** 1.3 * (1 - (.45 if run else .25) * q)
            u = start.z + (end.z - start.z) * smooth(q) + lift
            ankle = V(start.x + (0), f, u)
            middle = -78 if run else -20
            pitch = p0 + (middle - p0) * smooth(q / .35) if q < .35 else middle + (p1 - middle) * smooth((q - .35) / .60)
            toe = max(0.0, -p0) * (1 - smooth(q / .25))
        pose.leg(side, ankle, pitch)
        pose.set(f'toe_{side}', turn(x=toe * .92))
        # Arms swing against the legs.
        swing = -cos(sway + (0 if side == 'R' else pi) + (-.15 if run else -.25))
        side_out = s * 6                             # rest pose is away from the body: bring it in
        if run:
            pose.set(f'upper_arm_{side}', turn(z=-s * 6) @ turn(x=-18 + 42 * swing) @ turn(y=s * 8))
            pose.set(f'forearm_{side}', turn(z=-s * 22) @ turn(x=96 + 10 * swing))
            pose.set(f'hand_{side}', turn(x=4))
        else:
            pose.set(f'upper_arm_{side}', turn(x=1 + 24 * swing) @ turn(y=side_out))
            pose.set(f'forearm_{side}', turn(z=-s * 8) @ turn(x=16 + 12 * max(-.4, swing)))
            pose.set(f'hand_{side}', turn(x=3 + 4 * swing))
    return pose


def standing(phase):
    """Weight on the right leg, breathing, looking around a little."""
    pose = Pose()
    pose.stretch = 0
    breath = sin(4 * pi * phase)
    slow = sin(2 * pi * phase)
    pose.set('hips', turn(y=-2.2 + .5 * slow, z=3), V(.016 + .005 * slow, -.004, .961 + .0015 * breath))
    pose.set('spine', turn(x=.6 * breath, y=1.8 - .4 * slow, z=-1))
    pose.set('chest', turn(x=1.2 * breath, y=1.2, z=-1 + 1.0 * slow))
    pose.set('neck', turn(x=-1.0 * breath, z=4 * slow))
    pose.set('head', turn(x=-2 + 1.2 * sin(2 * pi * phase + 1), y=.8 * slow, z=8 * slow))
    pose.leg('R', V(.095, -.030, .095), 0)
    pose.leg('L', V(-.125, .055, .095), 0)
    for side, s in (('R', 1), ('L', -1)):
        pose.world[f'foot_{side}'] = turn(z=s * (9 if side == 'R' else 16))
        pose.set(f'toe_{side}', turn())
        pose.set(f'upper_arm_{side}', turn(x=-2 + .8 * breath) @ turn(y=s * (7 - .8 * breath)))
        pose.set(f'forearm_{side}', turn(z=-s * 10) @ turn(x=14 + .8 * slow))
        pose.set(f'hand_{side}', turn(x=4))
    return pose


def airborne(phase):
    pose = Pose()
    pose.stretch = 0
    sway = sin(2 * pi * phase)
    pose.set('hips', turn(x=-6), V(0, 0, .960))
    pose.set('spine', turn(x=-3))
    pose.set('chest', turn(x=-2, z=1.5 * sway))
    pose.set('neck', turn(x=4))
    pose.set('head', turn(x=4))
    pose.leg('R', V(.095, .190, .300 + .01 * sway), -18)
    pose.leg('L', V(-.100, -.170, .200 - .01 * sway), -40)
    for side, s in (('R', 1), ('L', -1)):
        pose.set(f'toe_{side}', turn(x=8))
        pose.set(f'upper_arm_{side}', turn(x=(-24 if side == 'R' else 30) + 3 * sway) @ turn(y=-s * 16))
        pose.set(f'forearm_{side}', turn(z=-s * 14) @ turn(x=48))
        pose.set(f'hand_{side}', turn())
    return pose


def record(name, duration, sample, frames):
    """Keys for one loop, first and last alike."""
    action = bpy.data.actions.new(name)
    rig.animation_data_create()
    rig.animation_data.action = action
    last = {}
    stretch = 0
    for i in range(frames + 1):
        pose = sample((i / frames) % 1.0)
        stretch = max(stretch, pose.stretch)
        time = 1 + duration * FPS * i / frames
        for bone in rig.pose.bones:
            bone.rotation_mode = 'QUATERNION'
            parent = PARENT[bone.name]
            relative = (pose.world[parent].inverted() @ pose.world[bone.name]) if parent else pose.world[bone.name]
            rest = armature.bones[bone.name].matrix_local.to_3x3()
            q = (rest.inverted() @ relative @ rest).to_quaternion()
            if bone.name in last and last[bone.name].dot(q) < 0:
                q.negate()
            last[bone.name] = q.copy()
            bone.rotation_quaternion = q
            bone.keyframe_insert('rotation_quaternion', frame=time)
            if not parent:
                bone.location = rest.inverted() @ (pose.at[bone.name] - REST[bone.name])
                bone.keyframe_insert('location', frame=time)
    for curve in action.fcurves:
        for key in curve.keyframe_points:
            key.interpolation = 'LINEAR'
    action.use_fake_user = True
    track = rig.animation_data.nla_tracks.new()
    track.name = name
    track.strips.new(name, 1, action)
    track.mute = True
    rig.animation_data.action = None
    print(f'CLIP {name} {duration:.3f} s, legs too short by at most {max(0, stretch) * 1000:.1f} mm')
    return action


actions = {
    'idle': record('idle', 6.0, standing, 24),
    'walk': record('walk', WALK['stride'] / WALK['speed'], lambda p: gait(WALK, p), 26),
    'run': record('run', RUN['stride'] / RUN['speed'], lambda p: gait(RUN, p), 24),
    'air': record('air', 1.2, airborne, 6),
}

bpy.ops.object.select_all(action='DESELECT')
for o in [rig] + body:
    o.select_set(True)
bpy.context.view_layer.objects.active = rig
bpy.ops.export_scene.gltf(filepath=args.output, export_format='GLB', use_selection=True, export_normals=True, export_materials='EXPORT', export_yup=True,
                          export_skins=True, export_animations=True, export_animation_mode='NLA_TRACKS', export_force_sampling=True, export_frame_step=1,
                          export_optimize_animation_size=True, export_image_format='AUTO')
print('EXPORTED explorer,', triangles, 'triangles', sorted(((n, k) for k, n in census.items()), reverse=True)[:24])

# --- Pictures ----------------------------------------------------------------------------------------
if args.render:
    folder = Path(args.render)
    folder.mkdir(parents=True, exist_ok=True)
    floor = bpy.data.meshes.new('floor')
    floor.from_pydata([(-40, -40, 0), (40, -40, 0), (40, 40, 0), (-40, 40, 0)], [], [(0, 1, 2, 3)])
    grey = bpy.data.materials.new('Studio floor')
    grey.use_nodes = True
    grey.node_tree.nodes.get('Principled BSDF').inputs['Base Color'].default_value = (.23, .25, .25, 1)
    floor.materials.append(grey)
    scene.collection.objects.link(bpy.data.objects.new('floor', floor))
    world = bpy.data.worlds.new('Studio')
    world.use_nodes = True
    world.node_tree.nodes.get('Background').inputs[0].default_value = (.30, .32, .35, 1)
    world.node_tree.nodes.get('Background').inputs[1].default_value = .6
    scene.world = world

    def look(o, position, target):
        o.location = position
        o.rotation_euler = (Vector(target) - Vector(position)).to_track_quat('-Z', 'Y').to_euler()

    for position, energy, size in (((2.5, -4, 4.5), 620, 3), ((-4, -1.5, 3), 330, 3), ((.5, 4.5, 4), 620, 3)):
        light = bpy.data.lights.new('light', 'AREA')
        light.energy, light.shape, light.size = energy, 'DISK', size
        o = bpy.data.objects.new('light', light)
        scene.collection.objects.link(o)
        look(o, position, (0, 0, 1))
    camera = bpy.data.objects.new('camera', bpy.data.cameras.new('camera'))
    camera.data.type = 'ORTHO'
    scene.collection.objects.link(camera)
    scene.camera = camera
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = args.samples
    scene.cycles.use_denoising = False
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'

    def shoot(name, clip, phase, position, target, scale, size):
        rig.animation_data.action = actions[clip]
        first, end = actions[clip].frame_range
        time = first + (end - first) * phase
        scene.frame_set(int(time), subframe=time % 1)
        look(camera, position, target)
        camera.data.ortho_scale = scale
        scene.render.resolution_x, scene.render.resolution_y = size
        scene.render.filepath = str(folder / f'{name}.png')
        bpy.ops.render.render(write_still=True)

    shoot('front', 'idle', .1, (2.6, -5, 1.9), (0, 0, .96), 2.15, (620, 1000))
    shoot('back', 'idle', .1, (-2.4, 5, 2.2), (0, 0, .96), 2.15, (620, 1000))
    shoot('face', 'idle', .1, (1.2, -4, 1.9), (0, 0, 1.62), .62, (700, 700))
    for k in range(6):
        shoot(f'walk{k}', 'walk', k / 6, (6, -.8, 1.2), (0, 0, .95), 2.1, (420, 560))
        shoot(f'run{k}', 'run', k / 6, (6, -.8, 1.2), (0, 0, .95), 2.2, (420, 560))
