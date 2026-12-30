"""Surface of the SHERP: wheels, exterior equipment, colours and baked shading.

generate_sherp.py builds and checks the vehicle itself (hull, cabin, entrances,
controls) and calls finish() last. Nothing here changes a hinge, an opening or
the overall dimensions, which the physics and boarding in Render rely on.

Positions are (right, forward, up) in metres, tools are in vehicle_kit.py.
"""
from math import atan, cos, pi, radians, sin

import bmesh
import bpy
from mathutils import Matrix, Vector

from vehicle_kit import *

# name used by generate_sherp.py: linear colour, roughness, metallic, dust, emission
PALETTE = {
    'Expedition ochre - painted aluminium': ((.540, .150, .020), .40, .10, .16, 0),
    'Roof - warm white paint': ((.500, .470, .385), .45, .05, .16, 0),
    'Lower ochre panels': ((.060, .066, .062), .45, .20, .26, 0),
    'Charcoal powder-coated steel': ((.030, .033, .034), .50, .40, .28, 0),
    'Protective hull coating': ((.052, .056, .054), .70, .10, .55, 0),
    'Rubber seals and black trim': ((.016, .018, .019), .75, .0, .15, 0),
    'Brushed grey steel': ((.300, .310, .305), .40, .80, .20, 0),
    'Dark grey seat upholstery': ((.052, .058, .060), .90, .0, .06, 0),
    'Dashboard': ((.035, .040, .042), .65, .0, .04, 0),
    'Insulated cabin lining': ((.170, .180, .170), .90, .0, .04, 0),
    'Control grip rubber': ((.020, .022, .024), .80, .0, .05, 0),
    'Instrument face': ((.014, .020, .022), .70, .0, .0, 0),
    'Instrument markings': ((.780, .815, .740), .55, .0, .0, .2),
    'Seat belt webbing': ((.045, .053, .053), .90, .0, .05, 0),
    'Headlight optics': ((.800, .860, .880), .15, .0, .05, .25),
    'Tail light lenses': ((.500, .018, .012), .25, .0, .08, .25),
    'Amber side markers': ((.800, .270, .030), .25, .0, .08, .20),
    'Safety accent': ((.780, .400, .050), .40, .0, .10, 0),
    'Tyre paddles': ((.024, .024, .023), .80, .0, .14, 0),
    RUBBER: ((.020, .020, .020), .85, .0, .15, 0),
    'Rim, graphite': ((.070, .074, .074), .45, .60, .25, 0),
}
PAINT, ROOF, LOWER, CHARCOAL, HULL, SEAL = list(PALETTE)[:6]
PADDLE, GRAPHITE = list(PALETTE)[-2:]
WHEELS = {'wheel_FL': (-1, .90), 'wheel_FR': (1, .90), 'wheel_RL': (-1, -.90), 'wheel_RR': (1, -.90)}
RADIUS, HALF = .80, .31


def wheel(name, o, f):
    """Low-pressure balloon tyre with swept paddles on a beadlock rim; o: outer side."""
    centre, axis = V(o * .95, f, RADIUS), Vector((1, 0, 0))

    def at(x, rad, a):
        return centre + Vector((o * x, rad * cos(a), rad * sin(a)))

    half = [(.262, .300), (.283, .352), (.298, .420), (.307, .490), (.309, .555), (.300, .620), (.276, .672), (.225, .704),
            (.150, .721), (.070, .729), (0, .731)]
    outline = half + [(-x, rad) for x, rad in reversed(half[:-1])]
    lathe(centre, axis, outline, RUBBER, name, 120, closed=True)
    for s in (-1, 1):
        # Sidewall rings, rim protector and short ribs in the bulge.
        for x, rad, high in ((.2905, .385, .006), (.3035, .455, .005), (.3085, .530, .0035)):
            lathe(centre, axis, [(s * (x - .006), rad - .010), (s * (x + high * .3), rad - .005), (s * (x + high * .3), rad + .005), (s * (x - .006), rad + .010)],
                  RUBBER, name, 120, closed=True)
        for k in range(52):
            a = 2 * pi * k / 52
            box(centre + Vector((s * .2994, .596 * cos(a), .596 * sin(a))), (.012, .060, .013), RUBBER, .003,
                Matrix.Rotation(a, 3, 'X') @ Matrix.Rotation(s * .16, 3, 'Z'), name, 1)
        # Paddles: one swept, tapering blade per side, both sides interlocking.
        count = 25
        for k in range(count):
            start = 2 * pi * (k + (.5 if s > 0 else 0)) / count
            rings = []
            for i in range(11):
                t = i / 10
                x = -.030 + .322 * t
                root = .725 - .010 * t - .118 * max(0, t - .62) ** 1.7 * 4.2
                tip = RADIUS - .0005 - .004 * t - .112 * max(0, t - .60) ** 1.7 * 4.6
                lead = start + .235 * t ** 1.25
                thick = (.030 + .016 * t) / RADIUS
                ring = []
                for rad, shift in ((root - .012, -1.25), (root + (tip - root) * .55, -.80), (tip - .008, -.60), (tip, -.42), (tip, .30), (tip - .008, .52),
                                   (root + (tip - root) * .45, .85), (root - .012, 1.55)):
                    a = lead + thick * shift
                    ring.append(centre + Vector((s * x, rad * sin(a), rad * cos(a))))
                rings.append(ring)
            loft(rings, PADDLE, name)
    # Rim: barrel, beadlock ring with bolts, dished face with ribs.
    lathe(centre, axis, [(o * x, rad) for x, rad in ((-.262, .302), (-.262, .275), (.180, .275), (.190, .262), (.262, .302))], GRAPHITE, name, 72, closed=True)
    lathe(centre, axis, [(o * .258, .292), (o * .283, .294), (o * .289, .302), (o * .289, .340), (o * .283, .347), (o * .262, .347)], STEEL, name, 96, closed=True)
    for k in range(24):
        bolt(at(.289, .321, 2 * pi * k / 24), axis * o, .0085, name)
    lathe(centre, axis, [(o * x, rad) for x, rad in ((.180, .276), (.212, .262), (.216, .235), (.190, .205), (.184, .160), (.205, .150))], GRAPHITE, name, 72)
    for k in range(10):
        a = 2 * pi * k / 10
        rings = []
        for rad, x, wide, deep in ((.150, .200, .024, .020), (.190, .205, .020, .018), (.230, .222, .018, .012), (.268, .226, .022, .010)):
            along = Vector((0, -sin(a), cos(a)))
            middle = at(x, rad, a)
            rings.append([middle + along * (wide * c) + axis * (o * deep * d) for c, d in ((-1, -1), (1, -1), (.62, .8), (-.62, .8))])
        loft(rings, GRAPHITE, name)
    # Planetary hub with bolts, drain plugs and the hose of the tyre inflation.
    lathe(centre, axis, [(o * x, rad) for x, rad in ((.190, .150), (.236, .148), (.244, .140), (.246, .104), (.276, .100), (.284, .090), (.286, .046), (.300, .042),
                                                     (.303, .034), (.304, .002))], CAST, name, 72)
    for k in range(12):
        bolt(at(.2445, .122, 2 * pi * k / 12), axis * o, .0080, name)
    for k in range(3):
        bolt(at(.286, .070, 2 * pi * k / 3 + .4), axis * o, .0075, name, 'Safety accent')
    sweep(bend([at(.300, .010, 1.2), at(.3035, .060, 1.2), at(.296, .170, 1.28), at(.296, .270, 1.36), at(.292, .300, 1.38)], .05, .015), .0062, SEAL, name, 10)
    rod(at(.284, .302, 1.38), at(.300, .302, 1.38), .0085, STEEL, name, 12)
    # Inner side.
    lathe(centre, axis, [(-o * x, rad) for x, rad in ((.240, .276), (.232, .150), (.262, .140), (.268, .110))], CAST, name, 48)


def lamp(centre, radius, direction, material=CHARCOAL):
    d = Vector(direction).normalized()
    c = Vector(centre)
    lathe(c - d * .030, d, [(0, radius * .80), (.018, radius * 1.10), (.034, radius * 1.12), (.040, radius * 1.05), (.036, radius * .94)], material, sides=44)
    lathe(c, d, [(.000, radius * .95), (.007, radius * .92), (.014, radius * .60), (.017, radius * .02)], 'Headlight optics', sides=44)
    lathe(c + d * .013, d, [(0, radius * .60), (.004, radius * .58), (.0045, radius * .44), (.001, radius * .42)], STEEL, sides=36)


def equipment():
    front = Vector((0, -1, .31)).normalized()

    def nose(u, out):
        """Forward position of the sloping front at a height."""
        return 1.64 - .31 * (u - 1.0) + out

    for s in (-1, 1):
        # Twin round headlamps in the housings, guarded by two bars.
        for x in (.470, .552):
            lamp(V(s * x, nose(1.440, .101), 1.440), .036, front)
        for u in (1.421, 1.459):
            rod(V(s * .425, nose(u, .122), u), V(s * .597, nose(u, .122), u), .0032, CHARCOAL, sides=8)
        # Mirrors on the front pillars.
        pipe([V(s * .770, 1.400, 1.800), V(s * .880, 1.440, 1.850), V(s * .935, 1.440, 1.905)], .0090, CHARCOAL, .04, sides=12)
        pipe([V(s * .772, 1.345, 1.985), V(s * .880, 1.420, 2.010), V(s * .935, 1.440, 1.985)], .0080, CHARCOAL, .04, sides=12)
        pillow(V(s * .960, 1.440, 1.945), (.145, .052, .235), CHARCOAL, Matrix.Rotation(-s * .12, 3, 'Z'), power=4)
        pillow(V(s * .957, 1.416, 1.945), (.125, .010, .210), STEEL, Matrix.Rotation(-s * .12, 3, 'Z'), power=5)
        # Marker lamps and stiffeners on the mudguards, mud flaps behind.
        for f, u in ((1.500, 1.692), (-1.500, 1.690)):
            lathe(V(s * 1.070, f, u), (0, 0, 1), [(0, .030), (.010, .030), (.022, .024), (.028, .002)], 'Amber side markers', sides=24)
        for f in (1.30, 1.06, .82, .58, -.50, -1.36):
            box(V(s * .955, f, 1.738), (.330, .022, .008), CHARCOAL, .003)
            for x in (.80, 1.10):
                bolt(V(s * x, f, 1.7415), (0, 0, 1), .0060)
        panel([V(s * .815, -1.630, 1.300), V(s * 1.125, -1.630, 1.300), V(s * 1.125, -1.645, 1.585), V(s * .815, -1.645, 1.585)], SEAL, .010, cuts=6)
        rod(V(s * .815, -1.652, 1.575), V(s * 1.125, -1.652, 1.575), .0070, STEEL, sides=10)
        # Expedition case strapped to the rear mudguard.
        case(V(s * .960, -.930, 1.829), (.270, .680, .165), CAN)
        for f in (-.72, -1.14):
            strap([V(s * 1.112, f, 1.745), V(s * 1.104, f, 1.918), V(s * .816, f, 1.918), V(s * .808, f, 1.745)], .032, BELT, side=(0, 1, 0))
            box(V(s * 1.103, f, 1.835), (.012, .042, .030), STEEL, .003)
        # Rivets along the shell seams.
        seam = [(1.330, 2.075), (.300, 2.225), (-1.000, 2.305), (-1.520, 2.208)]
        for (f0, u0), (f1, u1) in zip(seam, seam[1:]):
            count = max(2, int(abs(f1 - f0) / .115))
            for k in range(count):
                t = (k + .5) / count
                lathe(V(s * .7705, f0 + (f1 - f0) * t, u0 + (u1 - u0) * t), (s, 0, 0), [(0, .0075), (.0025, .0065), (.0040, .0010)], PAINT, sides=10)
        for k in range(17):
            f = .235 - k * .104
            lathe(V(s * .7705, f, 1.800), (s, 0, 0), [(0, .0065), (.0022, .0056), (.0034, .0010)], PAINT, sides=10)
        # Work lamps on the roof guard, clamps where the tubes meet.
        for f in (-.300, -1.050):
            box(V(s * .802, f, 2.442), (.040, .150, .058), CHARCOAL, .010)
            for k in range(4):
                box(V(s * .8235, f - .051 + k * .034, 2.442), (.006, .027, .040), 'Headlight optics', .003, segments=1)
        for f, u, d in ((.270, 2.480, (0, -1, 0)), (-1.350, 2.480, (0, -1, 0))):
            lathe(V(s * .750, f, u) - Vector(d) * -.020, d, [(-.030, .0365), (-.030, .0360), (.030, .0360), (.030, .0365)], STEEL, sides=30, closed=True)
        for k in range(3):
            # Lashing rings on the roof guard.
            c = V(s * .712, .02 - k * .52, 2.470)
            sweep([c + Vector((.016 * cos(q), .016 * sin(q), 0)) for q in [2 * pi * j / 16 for j in range(16)]], .0035, STEEL, sides=6, closed=True)
    # Raised air intake at the right door pillar, exhaust stack on the left.
    box(V(.834, .236, 1.935), (.066, .082, .860), CHARCOAL, .014)
    for u in (1.62, 1.95, 2.26):
        box(V(.800, .236, u), (.050, .100, .022), STEEL, .004)
    pillow(V(.838, .262, 2.412), (.094, .165, .170), CHARCOAL, power=5)
    for k in range(6):
        box(V(.838, .3445, 2.360 + k * .021), (.070, .006, .007), SEAL, .001, segments=1)
    rod(V(-.838, .236, 1.520), V(-.838, .236, 2.330), .026, EXHAUST, sides=24)
    pipe([V(-.838, .236, 2.320), V(-.838, .236, 2.385), V(-.870, .190, 2.430)], .026, EXHAUST, .045, sides=24)
    lathe(V(-.838, .236, 1.660), (0, 0, 1), [(0, .034), (0, .041), (.560, .041), (.560, .034)], STEEL, sides=36, closed=True)
    for k in range(9):
        for a in (-.75, 0, .75):
            q = Vector((-cos(a), sin(a), 0))
            lathe(V(-.838, .236, 1.710 + k * .058) + q * .0405, q, [(0, .0095), (.0010, .0090), (.0011, .0002)], SEAL, sides=12)
    for u in (1.70, 2.17):
        box(V(-.796, .236, u), (.050, .060, .022), STEEL, .004)
    # Solar panel on the main roof, traction boards and shovel on the front slope.
    box(V(0, -.270, 2.4765), (1.040, .800, .022), ALUM, .004)
    for i in range(6):
        for j in range(4):
            box(V(-.4125 + i * .165, -.270 - .285 + j * .190, 2.4885), (.157, .182, .0020), 'Instrument face', .0004, segments=1)
            for k in range(3):
                box(V(-.4125 + i * .165, -.270 - .285 + j * .190 - .0455 + k * .0455, 2.4898), (.157, .0012, .0004), STEEL, 0, segments=1)
    slope = atan(.31 / 1.03)
    tilted = Matrix.Rotation(slope, 3, 'X')
    base = V(0, .795, 2.285)

    def on_roof(x, along, out):
        return base + tilted @ Vector((x, along, out))

    for k, x in enumerate((-.400, -.160)):
        box(on_roof(x, 0, .040), (.215, .900, .014), CAN if k else TRIM, .005, tilted)
        for i in range(12):
            for j in range(3):
                box(on_roof(x - .066 + j * .066, -.400 + i * .073, .050), (.030, .040, .012), CAN if k else TRIM, .004, tilted, segments=1)
    rod(on_roof(.150, -.420, .045), on_roof(.150, .270, .045), .0135, TAN, sides=16)
    lathe(on_roof(.150, .285, .045), tilted @ Vector((0, 1, 0)), [(-.030, .017), (.040, .019), (.060, .012)], STEEL, sides=20)
    panel([on_roof(.070, .310, .050), on_roof(.230, .310, .050), on_roof(.205, .470, .045), on_roof(.095, .470, .045)], STEEL, .004, crown=.012, cuts=8)
    rod(on_roof(.090, -.420, .045), on_roof(.210, -.420, .045), .0120, SEAL, sides=14)
    roll(on_roof(.330, .340, .078), on_roof(.330, -.330, .078), .062, GREEN)
    for along in (-.230, .230):
        strap([on_roof(-.540, along, .026), on_roof(-.505, along, .062), on_roof(.060, along, .062), on_roof(.265, along, .070), on_roof(.330, along, .146),
               on_roof(.395, along, .070), on_roof(.440, along, .026)], .030, BELT, side=(0, 1, 0))
    # Beacon and aerial base on the tail slope.
    lathe(V(-.420, -1.240, 2.425), (0, .11, 1), [(0, .046), (.016, .046), (.018, .038), (.052, .036), (.064, .024), (.066, .002)], 'Amber side markers', sides=36)
    lathe(V(-.420, -1.240, 2.423), (0, .11, 1), [(0, .054), (.014, .052), (.016, .046)], CHARCOAL, sides=36)
    lathe(V(.420, -1.240, 2.425), (0, .11, 1), [(0, .030), (.010, .029), (.018, .016), (.046, .010), (.050, .002)], SEAL, sides=24)
    # Winch behind the front bumper, fairlead and hook.
    rod(V(-.125, 1.585, .895), V(.125, 1.585, .895), .046, STEEL, sides=26)
    for k in range(14):
        lathe(V(-.117 + k * .018, 1.585, .895), (1, 0, 0), [(-.006, .047), (0, .053), (.006, .047)], ALUM, sides=22)
    box(V(-.195, 1.575, .900), (.130, .130, .130), CHARCOAL, .018)
    box(V(.190, 1.575, .900), (.120, .120, .125), CHARCOAL, .018)
    box(V(0, 1.648, .895), (.230, .012, .072), ALUM, .006)
    box(V(0, 1.6550, .895), (.150, .006, .026), SEAL, .003)
    pipe([V(.010, 1.655, .895), V(.012, 1.675, .880), V(.012, 1.672, .845), V(-.010, 1.668, .835), V(-.016, 1.668, .855)], .0075, FIRE, .012, sides=10)
    # Tow hitch and shackles at the rear, number plate and lamp.
    box(V(0, -1.600, .960), (.090, .130, .090), CHARCOAL, .010)
    box(V(0, -1.668, .960), (.060, .010, .060), SEAL, .003)
    for s in (-1, 1):
        lathe(V(s * .330, -1.640, .960), (1, 0, 0), [(-.012, .034), (0, .040), (.012, .034), (.012, .020), (0, .015), (-.012, .020)], FIRE, sides=24, closed=True)
        box(V(s * .330, -1.605, .985), (.040, .050, .070), CHARCOAL, .006)
    box(V(.420, -1.634, 1.185), (.300, .006, .095), STEEL, .003)
    box(V(.420, -1.638, 1.243), (.080, .016, .014), CHARCOAL, .003)
    for x in (-.60, -.40, -.20, 0, .20, .60):
        bolt(V(x, -1.629, 1.128), (0, 1, 0), .0060)


def subdivide(o, longest):
    """Large sheets need vertices for the shading."""
    mesh = bmesh.new()
    mesh.from_mesh(o.data)
    bmesh.ops.triangulate(mesh, faces=list(mesh.faces))
    for _ in range(5):
        edges = [e for e in mesh.edges if e.calc_length() > longest and any(f.calc_area() > .0016 for f in e.link_faces)]
        if not edges:
            break
        bmesh.ops.subdivide_edges(mesh, edges=edges, cuts=1)
        bmesh.ops.triangulate(mesh, faces=[f for f in mesh.faces if len(f.verts) > 3])
    bmesh.ops.dissolve_degenerate(mesh, edges=list(mesh.edges), dist=1e-6)
    bmesh.ops.triangulate(mesh, faces=[f for f in mesh.faces if len(f.verts) > 3])
    mesh.to_mesh(o.data)
    mesh.free()
    o.data.validate(clean_customdata=True)


def soften(o):
    """Fresh normals after subdividing: smooth below 38 degrees, large faces first."""
    if o.data.has_custom_normals:
        bpy.ops.mesh.customdata_custom_splitnormals_clear()
    for polygon in o.data.polygons:
        polygon.use_smooth = True
    if hasattr(o.data, 'use_auto_smooth'):
        o.data.use_auto_smooth = True
        o.data.auto_smooth_angle = radians(38)
    else:
        o.data.set_sharp_from_angle(angle=radians(38))
    weighted = o.modifiers.new('Weighted normals', 'WEIGHTED_NORMAL')
    weighted.keep_sharp = True
    bpy.ops.object.modifier_apply(modifier=weighted.name)


def even_out(data):
    """The cabin's lapped sheets touch at some vertices; blend those dark spots
    with their neighbours."""
    layer = data.uv_layers.active.data
    shades = [Vector((0, 0)) for _ in data.vertices]
    for loop in data.loops:
        shades[loop.vertex_index] = layer[loop.index].uv.copy()
    for _ in range(4):
        sums = [value * 1.0 for value in shades]
        counts = [1] * len(shades)
        for edge in data.edges:
            a, b = edge.vertices
            sums[a] += shades[b]
            sums[b] += shades[a]
            counts[a] += 1
            counts[b] += 1
        shades = [total / count for total, count in zip(sums, counts)]
    for loop in data.loops:
        layer[loop.index].uv = shades[loop.vertex_index]


def finish(root, occlusion_rays):
    MATERIALS.update(PALETTE)
    for name, (o, f) in WHEELS.items():
        wheel(name, o, f)
    equipment()
    asset = bpy.context.scene.collection
    source = {}
    for name in PALETTE:
        if name in bpy.data.materials:
            source[bpy.data.materials[name]] = name
            bpy.data.materials[name].name = name + ' (plain)'
    existing = [o for o in root.children_recursive if o.type == 'MESH']
    bpy.context.view_layer.update()
    detail = empty(asset, 'exterior_equipment', Vector(), root)
    nodes, centres = {CHASSIS: detail}, {CHASSIS: Vector()}
    for name in WHEELS:
        nodes[name] = bpy.data.objects[name]
        centres[name] = nodes[name].matrix_world.translation.copy()
    built = build(asset, nodes, centres)
    ramps, entries = {}, []
    for o in existing:
        bpy.context.view_layer.objects.active = o
        for modifier in list(o.modifiers):
            bpy.ops.object.modifier_apply(modifier=modifier.name)
        subdivide(o, .13)
        for slot in o.material_slots:
            name = source.get(slot.material)
            if name:
                if name not in ramps:
                    ramps[name] = bpy.data.materials.get(name) or make_material(name)
                slot.material = ramps[name]
        while o.data.uv_layers:
            o.data.uv_layers.remove(o.data.uv_layers[0])
        soften(o)
        group = 'node ' + o.name
        nodes[group], centres[group] = o, o.matrix_world.translation.copy()
        entries.append((group, None, o))
    shade(built + entries, nodes, centres, set(WHEELS), occlusion_rays)
    for _, _, o in entries:
        even_out(o.data)
    triangles = 0
    for _, _, o in built + entries:
        o.data.calc_loop_triangles()
        triangles += len(o.data.loop_triangles)
    print('SHERP surface finished,', triangles, 'triangles')


def card(path):
    """Picture for the vehicle menu; the GLB is already written."""
    studio, cameras = render_studio(110, [('preview', (5.6, -7.2, 4.4), (0, .02, 1.17), 4.75)])
    render_views(studio, cameras, ['preview'], path.parent)
    (path.parent / 'preview.png').replace(path)
