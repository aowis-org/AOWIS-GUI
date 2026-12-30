"""Modelling tools shared by the vehicle generators: rounded boxes, tubes along
paths, turned parts, formed sheets, upholstery, straps, and the materials' colour
ramps with baked contact shading (u) and dust (v). Blender 4.0 or newer.

All positions are (right, forward, up) in metres, origin on the ground halfway
between the axles. glTF gets +X right, +Y up, +Z forward.
"""
from math import cos, pi, radians, sin, sqrt

import bmesh
import bpy
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree


def new_scene():
    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.object.delete(use_global=False)
    for old in list(bpy.data.materials):
        bpy.data.materials.remove(old)
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    return scene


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


def spring(a, b, coil_radius, turns, wire, material=COIL):
    a, b = Vector(a), Vector(b)
    d, u, w = frame_of(b - a)
    length = (b - a).length
    steps = turns * 14
    sweep([a + d * (length * i / steps) + coil_radius * (cos(2 * pi * turns * i / steps) * u + sin(2 * pi * turns * i / steps) * w)
           for i in range(steps + 1)], wire, material, sides=6)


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


# --- Merge, shade, bake ---------------------------------------------------------------
def collection(name):
    result = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(result)
    return result


def empty(asset, name, location, parent=None):
    o = bpy.data.objects.new(name, None)
    asset.objects.link(o)
    o.empty_display_size = .1
    if parent:
        o.parent = parent
    o.matrix_world = Matrix.Translation(location)
    bpy.context.view_layer.update()
    return o


def suspension_nodes(asset, nodes, centres, root):
    for name, (fixed, following) in suspension.items():
        nodes[name] = empty(asset, name, fixed, root)
        centres[name] = fixed
        if following is not None:
            empty(asset, name + '_follow', following, nodes[name])


def build(asset, nodes, centres):
    """One object per moving group and material, below that group's node."""
    used = {material for _, material in parts}
    materials = {name: make_material(name) for name in MATERIALS if name in used}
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
    return objects


def bake(asset, nodes, centres, turning_groups, occlusion_rays):
    """Builds and shades all parts. Turning groups only shade themselves; the
    others ignore them."""
    objects = build(asset, nodes, centres)
    shade(objects, nodes, centres, turning_groups, occlusion_rays)
    return objects


def shade(objects, nodes, centres, turning_groups, occlusion_rays):
    """Bakes openness and dust into the texture coordinates of (group, material,
    object) entries. Transparent faces cast no shade."""
    def collision_tree(groups):
        points, faces = [], []
        for group, _, o in objects:
            if group in groups:
                offset = len(points)
                points.extend(centres[group] + v.co for v in o.data.vertices)
                faces.extend([offset + i for i in p.vertices] for p in o.data.polygons
                             if not o.data.materials[p.material_index].blend_method == 'BLEND')
        return BVHTree.FromPolygons(points, faces)

    # Cosine-distributed directions around +Z.
    golden = pi * (3 - sqrt(5))
    rays = []
    for i in range(occlusion_rays):
        t = (i + .5) / occlusion_rays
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
    body = collision_tree(set(nodes) - set(turning_groups))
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


def render_studio(samples, views):
    """Lights, floor and one orthographic camera per (name, position, towards, scale)."""
    scene = bpy.context.scene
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
    for name, position, towards, scale in views:
        camera = bpy.data.cameras.new(name)
        camera.type, camera.ortho_scale = 'ORTHO', scale
        cameras[name] = studio_object(name, camera)
        cameras[name].location = position
        look_at(cameras[name], towards)
    scene.render.engine = 'CYCLES'
    scene.cycles.samples = samples
    scene.cycles.use_denoising = False   # not in every Blender build
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = .04
    scene.cycles.max_bounces = 5
    scene.render.image_settings.file_format = 'PNG'
    scene.view_settings.view_transform = 'AgX'
    scene.view_settings.look = 'AgX - Medium High Contrast'
    return studio, cameras


def export(asset, root, objects, centres, path):
    """Writes the GLB; returns its bounds in glTF axes and the triangle count."""
    bpy.ops.object.select_all(action='DESELECT')
    for o in asset.objects:
        o.select_set(True)
    bpy.context.view_layer.objects.active = root
    bpy.ops.export_scene.gltf(filepath=str(path), export_format='GLB', use_selection=True, export_apply=True, export_yup=True,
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
    return lows, highs, triangles


def render_views(studio, cameras, names, folder, person=None):
    scene = bpy.context.scene
    if person:
        before = set(bpy.data.objects)
        bpy.ops.import_scene.gltf(filepath=person)
        for o in set(bpy.data.objects) - before:
            for collection in list(o.users_collection):
                collection.objects.unlink(o)
            studio.objects.link(o)
    for name in names:
        scene.render.resolution_x, scene.render.resolution_y = (960, 800) if name == 'preview' else (1440, 1000)
        scene.camera = cameras[name]
        scene.render.filepath = str(folder / f'{name}.png')
        bpy.ops.render.render(write_still=True)
