"""Seated, helmeted desert buggy driver, about 1.78 m tall, in the buggy's
own model coordinates (positions from desert_buggy_layout.py). Limbs of one garment
are fused into a single body, so there are no joints between loose parts.
Run: blender -b -P tools/vehicle-models/generate_desert_buggy_driver.py -- assets/vehicles/desert-buggy-driver.glb
"""
import sys
from math import cos, pi, radians, sin, sqrt
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
import desert_buggy_layout as layout

OUTPUT = sys.argv[sys.argv.index('--') + 1]
bpy.ops.object.select_all(action='SELECT')
bpy.ops.object.delete(use_global=False)
X = -layout.SEAT_X


def V(x, f, u):
    return Vector((X + x, -f, u))


def material(name, colour, roughness):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    size = 32
    image = bpy.data.images.new(name, size, 4)
    pixels = []
    for _ in range(4):
        for column in range(size):
            shade = .20 + .80 * (column / (size - 1)) ** 1.2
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


JACKET = material('Riding jacket, olive grey', (.105, .115, .085), .85)
PANTS = material('Riding trousers, sand', (.215, .165, .105), .88)
ARMOUR = material('Protectors, charcoal', (.030, .033, .034), .6)
BOOT = material('Boots, brown leather', (.075, .042, .024), .6)
GLOVE = material('Gloves, black', (.022, .023, .024), .75)
SHELL = material('Helmet, warm white', (.62, .57, .47), .30)
STRIPE = material('Helmet stripe, orange', (.62, .17, .035), .35)
GOGGLE = material('Goggle lens, smoked', (.030, .038, .045), .12)
WEB = material('Harness, dark red', (.23, .025, .020), .85)
METAL = material('Buckles', (.50, .51, .50), .3)
objects = []


def ellipsoid(mesh, centre, radii, matrix=None):
    m = Matrix.Translation(centre) @ (matrix.to_4x4() if matrix else Matrix.Identity(4)) @ Matrix.Diagonal((*radii, 1))
    bmesh.ops.create_uvsphere(mesh, u_segments=32, v_segments=20, radius=1, matrix=m)


def limb(mesh, points, radii, flat=1.0, hint=(1, 0, 0)):
    """Smooth tapered limb through the points; radii at those points."""
    path, sizes = [], []
    n = len(points)
    for i in range(n - 1):
        p0, p1, p2, p3 = points[max(0, i - 1)], points[i], points[i + 1], points[min(n - 1, i + 2)]
        for k in range(10):
            t = k / 10
            path.append(.5 * ((2 * p1) + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (3 * p1 - p0 - 3 * p2 + p3) * t ** 3))
            blend = t * t * (3 - 2 * t)
            sizes.append(radii[i] + (radii[i + 1] - radii[i]) * blend)
    path.append(points[-1])
    sizes.append(radii[-1])
    sides, rings, u = 24, [], None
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
        ellipsoid(mesh, p, (size * .97,) * 3)


def add(name, mesh, mat, fuse=None, smooth=6, wrinkle=0.0, ratio=1.0):
    bmesh.ops.recalc_face_normals(mesh, faces=list(mesh.faces))
    data = bpy.data.meshes.new(name)
    mesh.to_mesh(data)
    mesh.free()
    o = bpy.data.objects.new(name, data)
    bpy.context.scene.collection.objects.link(o)
    bpy.context.view_layer.objects.active = o
    o.select_set(True)
    if fuse:
        for kind, values in (('REMESH', {'mode': 'VOXEL', 'voxel_size': fuse}), ('SMOOTH', {'factor': .6, 'iterations': smooth})):
            modifier = o.modifiers.new(kind, kind)
            for key, value in values.items():
                setattr(modifier, key, value)
            bpy.ops.object.modifier_apply(modifier=modifier.name)
    if wrinkle:
        for v, n in [(v, v.normal.copy()) for v in o.data.vertices]:
            p = v.co
            fold = sin(46 * p.z + 13 * p.y + 5 * sin(17 * p.x)) * sin(21 * p.y - 9 * p.x) + .5 * sin(71 * p.z - 31 * p.y + 19 * p.x)
            v.co = p + n * wrinkle * fold
    if ratio < 1:
        modifier = o.modifiers.new('Decimate', 'DECIMATE')
        modifier.ratio = ratio
        bpy.ops.object.modifier_apply(modifier=modifier.name)
    data = o.data
    data.materials.clear()
    data.materials.append(mat)
    for polygon in data.polygons:
        polygon.use_smooth = True
    if hasattr(data, 'use_auto_smooth'):
        data.use_auto_smooth = True
        data.auto_smooth_angle = radians(50)
    o.select_set(False)
    objects.append(o)
    return o


def both(function):
    for s in (-1, 1):
        function(s)


def at(p, s=1):
    return V(p[0] * s, p[1], p[2])


HANDS = {}
column = Vector((0, -layout.STEERING_LEAN[0], layout.STEERING_LEAN[1])).normalized()
wheel_up = column.cross(Vector((1, 0, 0))).normalized()
if wheel_up.z < 0:
    wheel_up = -wheel_up
wheel_centre = V(0, layout.STEERING_F, layout.STEERING_U)
for s in (-1, 1):
    angle = radians(12)
    HANDS[s] = wheel_centre + layout.STEERING_RADIUS * (Vector((s * cos(angle), 0, 0)) + wheel_up * sin(angle)) + column * .012

# Jacket: torso, shoulders and sleeves as one body.
mesh = bmesh.new()
hip, chest = V(0, layout.HIP[1] - .005, layout.HIP[2] + .03), V(0, -.200, .985)
neck = V(0, -.262, 1.215)
limb(mesh, [hip, V(0, -.150, .83), chest, V(0, -.243, 1.115), neck], [.150, .150, .172, .160, .062], flat=.70)
for s in (-1, 1):
    shoulder, elbow = at(layout.SHOULDER, s), at(layout.ELBOW, s)
    wrist = HANDS[s] + (elbow - HANDS[s]).normalized() * .085
    limb(mesh, [V(s * .10, -.255, 1.150), shoulder, shoulder.lerp(elbow, .5), elbow, elbow.lerp(wrist, .45), wrist],
         [.075, .074, .061, .052, .050, .036])
jacket = add('Jacket', mesh, JACKET, .0085, 5, .0016, .30)

# Trousers: pelvis, thighs and lower legs.
mesh = bmesh.new()
ellipsoid(mesh, V(0, layout.HIP[1] + .010, layout.HIP[2] + .005), (.168, .135, .095))
for s in (-1, 1):
    a, b, c = at(layout.HIP, s), at(layout.KNEE, s), at(layout.ANKLE, s)
    limb(mesh, [a, a.lerp(b, .5) + Vector((0, 0, .006)), b, b.lerp(c, .35) + Vector((0, 0, -.012)), c.lerp(b, .14)],
         [.090, .081, .062, .063, .048])
add('Trousers', mesh, PANTS, .0085, 5, .0016, .30)

# Boots with sole and heel; the right foot rests on the throttle.
for s in (-1, 1):
    ankle, knee = at(layout.ANKLE, s), at(layout.KNEE, s)
    toe = V(s * .085, layout.PEDAL_F - .015, layout.PEDAL_U + .050)
    heel = ankle + Vector((0, .010, -.062))
    mesh = bmesh.new()
    limb(mesh, [ankle.lerp(knee, .36), ankle.lerp(knee, .10), heel.lerp(ankle, .35), heel.lerp(toe, .55) + Vector((0, 0, .015)), toe],
         [.055, .049, .046, .043, .033])
    ellipsoid(mesh, heel, (.037, .042, .034))
    add('Boot', mesh, BOOT, .006, 4, 0, .35)
    d = (toe - heel).normalized()
    side = Vector((1, 0, 0))
    up = side.cross(d).normalized()
    if up.z < 0:
        up = -up
    mesh = bmesh.new()
    rings = []
    for t, wide in ((-.16, .026), (-.06, .037), (.25, .036), (.60, .043), (.88, .041), (1.10, .030), (1.20, .014)):
        middle = heel.lerp(toe, t) - up * .037
        rings.append([mesh.verts.new(middle + side * x * wide + up * h) for x, h in ((-1, 0), (1, 0), (1, .013), (-1, .013))])
    for a, b in zip(rings, rings[1:]):
        for j in range(4):
            mesh.faces.new((a[j], a[(j + 1) % 4], b[(j + 1) % 4], b[j]))
    mesh.faces.new(rings[0][::-1])
    mesh.faces.new(rings[-1])
    add('Sole', mesh, ARMOUR)

# Gloves gripping the rim: palm, four curled fingers and a thumb.
for s in (-1, 1):
    hand = HANDS[s]
    elbow = at(layout.ELBOW, s)
    back = (elbow - hand).normalized()
    radial = (hand - column * .012 - wheel_centre).normalized()
    along = column.cross(radial).normalized()
    mesh = bmesh.new()
    limb(mesh, [hand + back * .095, hand + back * .055 + column * .012, hand + column * .024], [.037, .037, .034], flat=.72, hint=along)
    for k in range(4):
        offset = along * (-.033 + .022 * k)
        rim = wheel_centre + radial * layout.STEERING_RADIUS + offset
        points = [rim + .030 * (cos(a) * column + sin(a) * radial) for a in (radians(20), radians(85), radians(150), radians(205))]
        limb(mesh, points, [.0125, .0120, .0110, .0095])
    thumb = along * (.045 if along.z > 0 else -.045)
    rim = wheel_centre + radial * layout.STEERING_RADIUS
    limb(mesh, [hand + column * .022 + thumb * .4, rim + thumb + column * .026 - radial * .010, rim + thumb * 1.35 - radial * .026], [.015, .0125, .010])
    add('Glove', mesh, GLOVE, .0048, 3, 0, .35)
    mesh = bmesh.new()
    limb(mesh, [hand + back * .120, hand + back * .085], [.043, .040])
    add('Cuff', mesh, GLOVE, .007, 2, 0, .5)

# Knee and elbow protectors, chest protector.
for s in (-1, 1):
    a, b, c = at(layout.HIP, s), at(layout.KNEE, s), at(layout.ANKLE, s)
    out = ((b - a).normalized() + (b - c).normalized()).normalized()
    mesh = bmesh.new()
    ellipsoid(mesh, b + out * .018, (.058, .062, .058))
    limb(mesh, [b.lerp(c, .16) + out * .024, b.lerp(c, .42) + out * .024], [.045, .036], flat=.8)
    add('Knee protector', mesh, ARMOUR, .006, 4, 0, .35)
    a, b, c = at(layout.SHOULDER, s), at(layout.ELBOW, s), HANDS[s]
    out = ((b - a).normalized() + (b - c).normalized()).normalized()
    mesh = bmesh.new()
    ellipsoid(mesh, b + out * .012, (.050, .050, .050))
    add('Elbow protector', mesh, ARMOUR, .006, 3, 0, .5)

# Helmet: full-face off-road shell with a cut-out, peak, chin bar and goggles.
head = at(layout.HEAD)
nod = Matrix.Rotation(radians(4), 3, 'X')


def H(x, f, u):
    return head + nod @ Vector((x, -f, u))


def helmet_shape(theta, phi):
    """theta from the crown, phi around it from the front."""
    direction = Vector((sin(theta) * sin(phi), sin(theta) * cos(phi), cos(theta)))
    long = .142 if direction.y < 0 else .135
    x, f, u = .117 * direction.x, long * direction.y, (.132 if direction.z > 0 else .125) * direction.z
    if direction.z < 0:
        x *= 1 - .10 * direction.z ** 2
        if direction.y > 0:
            f += .040 * (-direction.z) * direction.y ** 2 * 3.0
    return x, f, u


mesh = bmesh.new()
rows, columns = 36, 64
grid = {}
for i in range(rows + 1):
    theta = pi * .035 + (pi * .80 - pi * .035) * i / rows
    for j in range(columns):
        phi = 2 * pi * j / columns
        grid[i, j] = mesh.verts.new(H(*helmet_shape(theta, phi)))
stripe = bmesh.new()
for i in range(rows):
    for j in range(columns):
        theta = pi * .035 + (pi * .765) * (i + .5) / rows
        phi = 2 * pi * (j + .5) / columns
        if phi > pi:
            phi -= 2 * pi
        x, f, u = helmet_shape(theta, phi)
        if f > .045 and abs(x) < .086 and -.030 < u < .052:
            continue       # eye opening
        mesh.faces.new([grid[i, j], grid[i, (j + 1) % columns], grid[i + 1, (j + 1) % columns], grid[i + 1, j]])
mesh.faces.new([grid[0, j] for j in range(columns)][::-1])
for v in [v for v in mesh.verts if not v.link_faces]:
    mesh.verts.remove(v)
helmet = add('Helmet', mesh, SHELL)
modifier = helmet.modifiers.new('Shell', 'SOLIDIFY')
modifier.thickness, modifier.offset = .012, -1
bpy.context.view_layer.objects.active = helmet
bpy.ops.object.modifier_apply(modifier=modifier.name)


def band(points, width, thickness, mat, name, side):
    mesh = bmesh.new()
    rings = []
    for i, p in enumerate(points):
        d = (points[min(i + 1, len(points) - 1)] - points[max(0, i - 1)]).normalized()
        w = Vector(side(i) if callable(side) else side)
        w = (w - d * w.dot(d)).normalized()
        n = d.cross(w)
        rings.append([mesh.verts.new(p + w * a * width / 2 + n * b * thickness / 2) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))])
    for a, b in zip(rings, rings[1:]):
        for j in range(4):
            mesh.faces.new((a[j], a[(j + 1) % 4], b[(j + 1) % 4], b[j]))
    mesh.faces.new(rings[0][::-1])
    mesh.faces.new(rings[-1])
    return add(name, mesh, mat)


for x in (-.030, .030):
    points = []
    for k in range(25):
        theta, phi = radians(-52 + 155 * k / 24), pi
        px, pf, pu = helmet_shape(abs(theta), pi if theta > 0 else 0)
        points.append(H(x, pf * 1.012, pu * 1.012 - .0035))
    band(points, .014, .004, STRIPE, 'Stripe', (1, 0, 0))
# Peak
mesh = bmesh.new()
rings = []
for i in range(9):
    t = i / 8
    ring = []
    for j in range(17):
        a = -1 + 2 * j / 16
        x = a * (.098 - .020 * t)
        f = .062 + .125 * t - .030 * a * a - .012 * abs(a)
        ring.append(mesh.verts.new(H(x, f, .098 + .012 * t - .030 * t * t - .050 * a * a)))
    rings.append(ring)
for a, b in zip(rings, rings[1:]):
    for j in range(16):
        mesh.faces.new((a[j], a[j + 1], b[j + 1], b[j]))
peak = add('Helmet peak', mesh, SHELL)
modifier = peak.modifiers.new('Peak', 'SOLIDIFY')
modifier.thickness = .005
bpy.context.view_layer.objects.active = peak
bpy.ops.object.modifier_apply(modifier=modifier.name)
# Goggles and face behind the opening
mesh = bmesh.new()
ellipsoid(mesh, H(0, .022, -.004), (.098, .098, .110))
limb(mesh, [H(0, .010, -.03), H(0, -.006, -.110), V(0, -.262, 1.185)], [.075, .066, .072])
add('Balaclava and neck', mesh, GLOVE)
for wide, high, deep, mat, name in ((.083, .041, .122, ARMOUR, 'Goggle frame'), (.071, .031, .128, GOGGLE, 'Goggle lens')):
    mesh = bmesh.new()
    rings = []
    for i in range(9):
        t = i / 8 * 2 - 1
        ring = []
        for j in range(21):
            a = j / 20 * 2 - 1
            rounded = (1 - abs(t) ** 5 * .12)
            notch = .010 * max(0, 1 - abs(a) / .22) if t < 0 else 0
            ring.append(mesh.verts.new(H(a * wide * rounded, deep - .045 * a * a - .008 * t * t, .012 + t * high * (1 - abs(a) ** 6 * .25) + notch)))
        rings.append(ring)
    for a, b in zip(rings, rings[1:]):
        for j in range(20):
            mesh.faces.new((a[j], a[j + 1], b[j + 1], b[j]))
    goggles = add(name, mesh, mat)
    modifier = goggles.modifiers.new('Body', 'SOLIDIFY')
    modifier.thickness = .022 if mat is ARMOUR else .004
    bpy.context.view_layer.objects.active = goggles
    bpy.ops.object.modifier_apply(modifier=modifier.name)
strap_points = []
for k in range(41):
    phi = radians(48 + 264 * k / 40)
    x, f, u = helmet_shape(radians(84), phi)
    strap_points.append(H(x * 1.015, f * 1.015, u))
band(strap_points, .032, .003, ARMOUR, 'Goggle strap', (0, 0, 1))
# Chin vents
for x in (-.030, -.010, .010, .030):
    mesh = bmesh.new()
    across = x / .117
    px, pf, pu = helmet_shape(radians(128), across / sin(radians(128)))
    ellipsoid(mesh, H(px, pf + .001, pu), (.0055, .004, .013))
    add('Chin vent', mesh, ARMOUR)

# Harness worn over the jacket, following its surface.
tree = BVHTree.FromPolygons([v.co.copy() for v in jacket.data.vertices], [list(p.vertices) for p in jacket.data.polygons])


def on_body(p, lift=.006):
    hit = tree.ray_cast(p + Vector((0, -.4, .08)), Vector((0, .4, -.08)).normalized())
    return hit[0] + hit[1] * lift if hit[0] is not None else p


for s in (-1, 1):
    points = [V(s * .092, -.385, 1.205), V(s * .088, -.335, 1.232), V(s * .085, -.270, 1.222)]
    points += [on_body(V(s * (.083 - .055 * t), -.10, 1.165 - .375 * t)) for t in [k / 14 for k in range(15)]]
    band(points, .046, .004, WEB, 'Shoulder belt', (1, 0, 0))
    lap = [V(s * .205, -.215, .665)]
    lap += [on_body(V(s * .165 * (1 - t), 0, .735 + .045 * t), .008) for t in [k / 8 for k in range(8)]]
    band(lap, .046, .004, WEB, 'Lap belt', (0, 0, 1))
    clip = on_body(V(s * .071, 0, 1.085), .010)
    mesh = bmesh.new()
    bmesh.ops.create_cube(mesh, size=1, matrix=Matrix.Translation(clip) @ Matrix.Rotation(radians(18), 4, 'X') @ Matrix.Diagonal((.056, .008, .036, 1)))
    add('Adjuster', mesh, METAL)
buckle = on_body(V(0, 0, .785), .012)
mesh = bmesh.new()
bmesh.ops.create_cone(mesh, cap_ends=True, segments=28, radius1=.034, radius2=.030, depth=.018,
                      matrix=Matrix.Translation(buckle) @ Matrix.Rotation(radians(90 + 14), 4, 'X'))
add('Buckle', mesh, METAL)

# Ambient occlusion per vertex, looked up in the materials' ramps.
points, faces = [], []
for o in objects:
    offset = len(points)
    points.extend(v.co.copy() for v in o.data.vertices)
    faces.extend([offset + i for i in p.vertices] for p in o.data.polygons)
scene_tree = BVHTree.FromPolygons(points, faces)
golden, count = pi * (3 - sqrt(5)), 32
rays = [Vector((sqrt((i + .5) / count) * cos(golden * i), sqrt((i + .5) / count) * sin(golden * i), sqrt(1 - (i + .5) / count))) for i in range(count)]
triangles = 0
for o in objects:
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
            hit = scene_tree.ray_cast(v.co + n * .002, turn @ ray, .35)
            light += 1.0 if hit[0] is None else min(1.0, hit[3] / .35) * .75
        # The seat behind and below him takes light as well.
        light = light / count * (1 - .22 * max(0.0, n.y) - .18 * max(0.0, -n.z))
        values.append((.02 + .96 * min(1.0, light * 1.05), .5))
    layer = data.uv_layers.new(name='occlusion')
    for loop in data.loops:
        layer.data[loop.index].uv = values[loop.vertex_index]
    data.calc_loop_triangles()
    triangles += len(data.loop_triangles)
# From cockpit into vehicle coordinates.
for o in objects:
    o.data.transform(Matrix.Translation((0, -layout.COCKPIT_F, layout.COCKPIT_U)))
bpy.ops.object.select_all(action='SELECT')
bpy.ops.export_scene.gltf(filepath=OUTPUT, export_format='GLB', use_selection=True, export_normals=True, export_materials='EXPORT',
                          export_animations=False, export_image_format='AUTO')
print('EXPORTED driver', triangles, 'triangles')
