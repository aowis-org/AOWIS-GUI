#!/usr/bin/env python3
"""Original AOWIS expedition motorbike: big air/oil-cooled boxer twin, shaft
drive, spoked wheels, crash bars, aluminium cases. Blender 4.0 or newer, no
external assets; every part is our own design, without brand marks.

Positions are (right, forward, up) in metres, see motorbike_layout.py; modelling
tools and baked shading are in vehicle_kit.py.

Run: blender -b -t 8 -P generate_motorbike.py -- --output-dir output
"""
import argparse
import json
import sys
from math import atan2, cos, pi, radians, sin, sqrt
from pathlib import Path

import bpy
from mathutils import Matrix, Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import motorbike_layout as layout
from vehicle_kit import *

parser = argparse.ArgumentParser()
parser.add_argument('--output-dir', default='output')
parser.add_argument('--no-render', action='store_true')
parser.add_argument('--samples', type=int, default=48)
parser.add_argument('--view', choices=['all', 'front', 'rear', 'side', 'preview'], default='all')
parser.add_argument('--occlusion-rays', type=int, default=48)
args = parser.parse_args(sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else [])
OUT = Path(args.output_dir).resolve()
OUT.mkdir(parents=True, exist_ok=True)
new_scene()

# name: linear base colour, roughness, metallic, dust pick-up, emission
MATERIALS.update({
    'Tank paint, desert sand': ((.50, .355, .190), .30, .10, .10, 0),
    'Side paint, dark olive': ((.060, .068, .040), .35, .10, .30, 0),
    'Stripe, signal orange': ((.66, .19, .030), .35, .0, .20, 0),
    'Engine case, magnesium grey': ((.115, .115, .108), .45, .6, .35, 0),
    'Cylinder, bright alloy': ((.31, .31, .30), .35, .8, .28, 0),
    'Valve cover, bronze': ((.150, .085, .032), .32, .75, .16, 0),
    'Rim, gold anodised': ((.300, .175, .038), .30, .85, .24, 0),
    'Fork tube, gold': ((.480, .300, .075), .25, .85, .12, 0),
    'Luggage aluminium': ((.330, .335, .330), .45, .85, .30, 0),
})
TANK, SIDE, STRIPE, CASEMETAL, CYLINDER, COVER, GOLD, FORKTUBE, LUGGAGE = list(MATERIALS)[-9:]
SCREEN = 'Windscreen, smoked'       # transparent, made below

STEER, FORK = '10 STEERING | local Z steering axis', '11 FRONT_SUSPENSION | local Z fork axis'
FRONT, REAR = '12 FRONT_WHEEL | local Y axle', '21 REAR_WHEEL | local Y axle'
FF, FU = layout.FRONT_AXLE
RF, RU = layout.REAR_AXLE
UP = V(0, *layout.RAKE).normalized()        # up the fork


def smooth(stations, steps):
    """Catmull-Rom through tuples of numbers."""
    out, n = [], len(stations)
    for i in range(n - 1):
        a, b, c, d = stations[max(0, i - 1)], stations[i], stations[i + 1], stations[min(n - 1, i + 2)]
        for k in range(steps):
            t = k / steps
            out.append(tuple(.5 * (2 * q + (r - p) * t + (2 * p - 5 * q + 4 * r - s) * t * t + (3 * q - p - 3 * r + s) * t ** 3)
                             for p, q, r, s in zip(a, b, c, d)))
    out.append(stations[-1])
    return out


def hull(stations, paint, group=CHASSIS, power=2.6, sides=56, steps=8, x0=0):
    """Body along the vehicle through (forward, up, half width, height above, depth
    below). paint is a material, or a function of the ring angle 0..1 (0 right,
    .25 top, .5 left, .75 bottom) and the position 0..1 along the body."""
    rings = []
    for f, u, w, top, bottom in smooth(stations, steps):
        ring = []
        for j in range(sides):
            q = 2 * pi * j / sides
            c, s = cos(q), sin(q)
            x = max(w, .001) * (abs(c) ** (2 / power)) * (1 if c >= 0 else -1)
            z = max(top if s >= 0 else bottom, .001) * (abs(s) ** (2 / power)) * (1 if s >= 0 else -1)
            ring.append(V(x0 + x, f, u + z))
        rings.append(ring)
    if not callable(paint):
        loft(rings, paint, group)
        return
    points = [p for ring in rings for p in ring]
    faces = {}
    for i in range(len(rings) - 1):
        for j in range(sides):
            face = (i * sides + j, i * sides + (j + 1) % sides, (i + 1) * sides + (j + 1) % sides, (i + 1) * sides + j)
            faces.setdefault(paint((j + .5) / sides, (i + .5) / (len(rings) - 1)), []).append(face)
    faces.setdefault(paint(.25, 0), []).append(tuple(range(sides - 1, -1, -1)))
    faces.setdefault(paint(.25, 1), []).append(tuple((len(rings) - 1) * sides + j for j in range(sides)))
    for material, chosen in faces.items():
        used = sorted({i for face in chosen for i in face})
        number = {old: new for new, old in enumerate(used)}
        emit([points[i] for i in used], [tuple(number[i] for i in face) for face in chosen], material, group)


def plate(s, outline, surface, material, thickness=.005, corner=.035, out=0.0, scale=1.0, move=(0, 0), edge=.010):
    """Body panel with a free, rounded outline of (forward, up) points, following
    x = surface(forward, up); the edge is rolled inwards by `edge`."""
    points = [Vector((f, u)) for f, u in outline]
    n = len(points)
    middle = sum(points, Vector((0, 0))) / n
    ring = []
    for i in range(n):
        p, before, after = points[i], points[i - 1], points[(i + 1) % n]
        a, b = min(corner, (before - p).length * .48), min(corner, (after - p).length * .48)
        start, end = p + (before - p).normalized() * a, p + (after - p).normalized() * b
        curve = [(1 - t) ** 2 * start + 2 * t * (1 - t) * p + t * t * end for t in [k / 6 for k in range(7)]]
        following = after + (p - after).normalized() * min(corner, (p - after).length * .48)
        ring += curve + [end.lerp(following, k / 5) for k in range(1, 5)]
    ring = [middle + (p - middle) * scale + Vector(move) for p in ring]
    rings = []
    shares = [.04, .2, .4, .6, .76, .88, .95, .985, 1.0]
    for face in (0, 1):
        for t in (shares if face == 0 else reversed(shares)):
            row = []
            for p in ring:
                q = middle + Vector(move) + (p - middle - Vector(move)) * t
                roll_in = edge * max(0, (t - .86) / .14) ** 2
                row.append(V(s * (surface(q.x, q.y) + out - roll_in - face * thickness), q.x, q.y))
            rings.append(row)
    loft(rings, material)


# --- Wheels ----------------------------------------------------------------------
def spoked_wheel(group, axle, radius, half, rim_share, spindle):
    f, u = axle
    centre, axis = V(0, f, u), Vector((1, 0, 0))
    rim = radius * rim_share

    def at(x, rad, angle):
        return centre + Vector((x, rad * cos(angle), rad * sin(angle)))

    # Tyre with a round crown, as wide as the physics rolls on.
    profile = [(half * .70, rim * 1.015), (half * .90, rim * 1.09), (half * 1.0, radius * .835)]
    for k in range(9):
        a = radians(12 + 78 * k / 8)
        profile.append((half * .99 * cos(a), radius * (.845 + .118 * sin(a))))
    outline = profile + [(-x, rad) for x, rad in reversed(profile[:-1])] + [(-half * .55, rim * .985), (half * .55, rim * .985)]
    lathe(centre, axis, outline, RUBBER, group, 96, closed=True)
    # Knobs: centre pairs, intermediate and shoulder blocks, following the crown.
    count = 34
    for k in range(count):
        for row, (tilt_deg, length, wide, high) in enumerate(((83, .56, .30, .017), (57, .50, .27, .018), (28, .46, .24, .017))):
            for s in (-1, 1):
                a = 2 * pi * (k + (.5 if (row == 1) != (s > 0) else 0) * .9) / count
                q = radians(tilt_deg)
                x, rad = s * half * .99 * cos(q), radius * (.845 + .118 * sin(q))
                radial = Vector((0, cos(a), sin(a)))
                along = Vector((0, -sin(a), cos(a)))
                normal = (Vector((s * cos(q) / half, 0, 0)) * .050 + radial * sin(q)).normalized()
                across = along.cross(normal).normalized()
                turn = radians(14) * s * (1 if row != 1 else -1)
                x_axis = across * cos(turn) + along * sin(turn)
                y_axis = normal.cross(x_axis).normalized()
                lift = min(high, (radius - .0015 - rad) / max(.2, normal.dot(radial))) if row == 0 else high * .8
                box(centre + Vector((x, 0, 0)) + radial * rad + normal * (lift / 2 - .003),
                    (half * wide * 1.9, 2 * pi * radius / count * length, lift + .006), RUBBER, .003,
                    Matrix((x_axis, y_axis, normal)).transposed(), group, 1)
    # Gold drop-centre rim with raised spoke flanges.
    lathe(centre, axis, [(half * .74, rim * 1.045), (half * .80, rim * 1.02), (half * .74, rim * .965), (half * .56, rim * .945),
                         (half * .30, rim * .895), (-half * .30, rim * .895), (-half * .56, rim * .945), (-half * .74, rim * .965),
                         (-half * .80, rim * 1.02), (-half * .74, rim * 1.045), (-half * .60, rim * .985), (half * .60, rim * .985)],
          GOLD, group, 96, closed=True)
    # Hub and crossed spokes.
    hub = half * .62
    lathe(centre, axis, [(-hub, .020), (-hub, .050), (-hub + .008, .052), (-hub + .012, .034), (hub - .012, .034), (hub - .008, .052),
                         (hub, .050), (hub, .020)], BLACK, group, 48, closed=True)
    rod(V(-spindle, f, u), V(spindle, f, u), .0125, STEEL, group, 20)
    for s in (-1, 1):
        lathe(V(s * (spindle - .010), f, u), (s, 0, 0), [(0, .019), (.008, .019), (.010, .015)], STEEL, group, 6)
    spokes = 40
    for k in range(spokes):
        s = 1 if k % 2 else -1
        lead = radians(33) * (1 if (k // 2) % 2 else -1)
        a = 2 * pi * k / spokes
        start, end = at(s * (hub - .004), .046, a + lead), at(s * half * .42, rim * .945, a)
        rod(start, end, .0019, STEEL, group, 6, step=1)
        rod(end, end + (end - start).normalized() * -.016, .0036, GOLD, group, 6, step=1)
    # Valve and balance weights.
    rod(at(0, rim * .90, .4), at(0, rim * .79, .4), .0035, BLACK, group, 8)
    box(at(0, rim * .885, 2.2), (.012, .034, .005), STEEL, .001, Matrix.Rotation(2.2 - pi / 2, 3, 'X'), group, 1)


def brake_disc(group, x, axle, outer, inner, pegs=8):
    """Floating disc: drilled ring on a spider."""
    f, u = axle
    centre = V(x, f, u)
    lathe(centre, (1, 0, 0), [(-.0025, inner), (-.0025, outer), (.0025, outer), (.0025, inner)], STEEL, group, 72, closed=True)
    for k in range(36):
        a = 2 * pi * k / 36
        rad = inner + (outer - inner) * (.25 + .25 * (k % 3))
        for s in (-1, 1):
            lathe(centre + Vector((s * .0026, rad * cos(a), rad * sin(a))), (s, 0, 0), [(0, .0042), (.0003, .0001)], BLACK, group, 8)
    for k in range(pegs):
        a = 2 * pi * k / pegs
        along = Vector((0, cos(a), sin(a)))
        rod(centre + along * .040, centre + along * (inner + .004), .0065, GOLD, group, 8, step=1)
        rod(centre + along * inner - Vector((.0055, 0, 0)), centre + along * inner + Vector((.0055, 0, 0)), .007, BLACK, group, 12)
    lathe(centre, (1, 0, 0), [(-.004, .030), (-.004, .048), (.004, .048), (.004, .030)], GOLD, group, 40, closed=True)


spoked_wheel(FRONT, layout.FRONT_AXLE, layout.FRONT_RADIUS, .060, .705, .090)
for s in (-1, 1):
    brake_disc(FRONT, s * .066, layout.FRONT_AXLE, .158, .118)
spoked_wheel(REAR, layout.REAR_AXLE, layout.REAR_RADIUS, .085, .665, .125)
brake_disc(REAR, .066, layout.REAR_AXLE, .136, .100, 6)


# --- Fork, front mudguard and brakes ------------------------------------------------
def leg(x, t):
    """Point on a fork leg, t metres above the axle."""
    return V(x, FF, FU) + UP * t


raked = Matrix((Vector((1, 0, 0)), UP.cross(Vector((1, 0, 0))), UP)).transposed()
for s in (-1, 1):
    x = s * .108
    # Upside-down fork: slim bright tube below, wide gold tube above.
    rod(leg(x, .050), leg(x, .470), .0215, CYLINDER, FORK, 24)
    lathe(leg(x, .395), UP, [(0, .024), (.004, .034), (.022, .034), (.028, .029)], BLACK, STEER, 32)
    rod(leg(x, .405), leg(x, .905), .0285, FORKTUBE, STEER, 28)
    lathe(leg(x, .905), UP, [(0, .029), (.008, .029), (.012, .021), (.016, .021), (.017, .002)], BLACK, STEER, 32)
    lathe(leg(x, .917), UP, [(0, .011), (.010, .010), (.011, .001)], STRIPE, STEER, 6)
    # Axle lug with pinch bolts, radial four-piston caliper.
    box(leg(x, .030), (.052, .066, .115), CASEMETAL, .012, raked, FORK)
    for t in (.000, .055):
        bolt(leg(x, t) + V(s * .026, 0, 0), (s, 0, 0), .006, FORK)
    away = raked @ Vector((0, 1, 0))
    if away.y < 0:
        away = -away
    mount = leg(s * .083, .150) + away * .052
    box(mount, (.058, .058, .125), CASEMETAL, .013, raked, FORK)
    for t in (-.030, .030):
        lathe(mount + UP * t + V(s * .029, 0, 0), (s, 0, 0), [(0, .017), (.003, .017), (.005, .012)], STRIPE, FORK, 24)
    box(leg(s * .100, .150) + away * .024, (.020, .040, .070), CASEMETAL, .006, raked, FORK)
    sweep(bend([mount + UP * .062, mount + UP * .16 + away * .02, leg(s * .118, .40) + away * .035, leg(s * .080, .62) + away * .050], .05, .03),
          .0042, BLACK, FORK, 8)
for t, deep, high in ((.655, .070, .036), (.850, .066, .030)):
    # Triple clamps.
    box(leg(0, t), (.190, deep * .82, high), CASEMETAL, .010, raked, STEER)
    for s in (-1, 1):
        lathe(leg(s * .108, t - high / 2), UP, [(0, .037), (.003, .040), (high - .003, .040), (high, .037)], CASEMETAL, STEER, 36)
        bolt(leg(s * .108, t) - away * .040, -away, .006, STEER)
lathe(leg(0, .600), UP, [(0, .018), (0, .030), (.275, .030), (.280, .018)], BLACK, STEER, 28)
lathe(leg(0, .867), UP, [(0, .022), (.008, .022), (.010, .014)], STEEL, STEER, 6)
# Mudguard hugging the tyre, on stays.
rings = []
for k in range(41):
    a = radians(18 + 142 * k / 40)
    end = min(k, 40 - k) / 40
    wide = .076 * min(1, .55 + end * 5)
    ring = []
    for j in range(15):
        q = -1 + 2 * j / 14
        rad = layout.FRONT_RADIUS + .030 - .038 * abs(q) ** 2.6
        ring.append(V(q * wide, FF + rad * cos(a), FU + rad * sin(a)))
    inner = [V(q * wide * .965, FF + (layout.FRONT_RADIUS + .027 - .038 * abs(q) ** 2.6) * cos(a),
               FU + (layout.FRONT_RADIUS + .027 - .038 * abs(q) ** 2.6) * sin(a)) for q in [1 - 2 * j / 14 for j in range(15)]]
    rings.append(ring + inner)
loft(rings, SIDE, FORK)
for s in (-1, 1):
    for a in (62, 122):
        rod(leg(s * .092, .120), V(s * .073, FF + .372 * cos(radians(a)), FU + .372 * sin(radians(a))), .0065, BLACK, FORK, 10)

# --- Handlebar -----------------------------------------------------------------------
gx, gf, gu = layout.GRIP
ox, of, ou = layout.GRIP_OUTER
bar = [V(-ox, of, ou), V(-gx + .075, gf + .024, gu + .005), V(-.185, .385, 1.212), V(-.05, .398, 1.200)]
bar += [Vector((-p.x, p.y, p.z)) for p in reversed(bar)]
pipe(bar, .0115, BLACK, .10, STEER, 16)
rod(V(-.155, .378, 1.222), V(.155, .378, 1.222), .0065, STRIPE, STEER, 12)
for s in (-1, 1):
    base = leg(s * .045, .862)
    rod(base, V(s * .045, .398, 1.196), .015, CASEMETAL, STEER, 18)
    box(V(s * .045, .398, 1.203), (.032, .040, .036), CASEMETAL, .008, None, STEER)
    inner, outer = V(s * (gx - .068), gf + .021, gu + .004), V(s * ox, of, ou)
    along = (outer - inner).normalized()
    lathe(inner, along, [(0, .0135), (.002, .021), (.010, .021), (.012, .0165)] +
          [(.014 + .0045 * k, .0165 + .0011 * (k % 2)) for k in range(24)] + [(.126, .019), (.132, .019), (.133, .012)], BLACK, STEER, 24)
    rod(outer, outer + along * .022, .0145, CASEMETAL, STEER, 20)
    # Switch block, master cylinder with reservoir, folding lever.
    box(inner - along * .030, (.052, .040, .046), BLACK, .010, None, STEER)
    box(inner - along * .030 + V(0, -.022, .008), (.018, .006, .012), STRIPE if s > 0 else MARK, .002, None, STEER)
    box(inner - along * .070 + V(0, .024, .006), (.046, .052, .026), CASEMETAL, .008, None, STEER)
    lathe(inner - along * .075 + V(0, .030, .018), (0, 0, 1), [(0, .021), (.026, .021), (.030, .023), (.036, .023), (.037, .002)], BLACK, STEER, 28)
    sweep(bend([inner - along * .058 + V(0, .040, .004), inner - along * .030 + V(0, .062, .002), inner + along * .060 + V(0, .052, -.002),
                inner + along * .135 + V(0, .056, -.004)], .03, .012), lambda t: .0062 - .0018 * t, CASEMETAL, STEER, 10, flat=1.5)
    # Hand guard: alloy spine and a cupped shield.
    end = outer + along * .016
    pipe([end, V(s * .474, of + .085, ou + .004), V(s * .380, gf + .118, gu + .012), V(s * .215, .398, 1.214)], .0068, CASEMETAL, .05, STEER, 10)
    rings = []
    for k in range(17):
        t = k / 16
        x = s * (.255 + .228 * t)
        bulge = sin(pi * min(1, .12 + t * .95))
        ring = []
        for face, offset in ((1, 0), (-1, -.004)):
            for j in range(9):
                q = (-1 + j / 4) * face
                high = .030 + .036 * sin(pi * min(1, .15 + .72 * t))
                ring.append(V(x, gf + .098 + .032 * bulge - .10 * max(0, t - .72) ** 1.4 * 2 - .020 * q * q + offset, gu + .018 + q * high))
        rings.append(ring)
    loft(rings, BLACK, STEER)
    box(V(s * .375, gf + .1285, gu + .022), (.085, .0035, .010), STRIPE, .001, None, STEER)
    # Mirror.
    foot = inner - along * .062 + V(0, .010, .022)
    pipe([foot, foot + V(s * .010, .004, .070), V(s * .385, .300, 1.345), V(s * .398, .296, 1.375)], .0052, BLACK, .04, STEER, 10)
    turn = Matrix.Rotation(-s * .16, 3, 'Z')
    pillow(V(s * .405, .296, 1.402), (.150, .040, .096), BLACK, turn, STEER, 3.4)
    pillow(V(s * .404, .279, 1.402), (.134, .008, .080), CYLINDER, turn, STEER, 4)
    # Cables into the headstock.
    sweep(bend([inner - along * .085 + V(0, .040, 0), V(s * .20, .475, 1.190), V(s * .070, .470, 1.080), V(s * .060, .430, .960)], .10, .03),
          .0045, BLACK, STEER, 8)

# --- Frame -----------------------------------------------------------------------------
lathe(leg(0, .625), UP, [(0, .034), (.004, .041), (.030, .041), (.034, .036), (.186, .036), (.190, .041), (.214, .041), (.218, .034)], FRAME, sides=36)
for s in (-1, 1):
    pipe([leg(s * .030, .800), V(s * .105, .300, .985), V(s * .128, .080, .815), V(s * .118, -.200, .770)], .0165, FRAME, .10)
    pipe([leg(s * .030, .650), V(s * .110, .330, .770), V(s * .128, .235, .640)], .0165, FRAME, .07)
    rod(V(s * .110, .330, .775), V(s * .122, .100, .830), .012, FRAME)
    rod(V(s * .128, .235, .650), V(s * .122, .100, .830), .012, FRAME)
    # Subframe.
    pipe([V(s * .118, -.170, .775), V(s * .122, -.480, .815), V(s * .110, -.900, .900), V(s * .080, -1.010, .915)], .0125, FRAME, .08)
    pipe([V(s * .112, -.215, .560), V(s * .128, -.420, .720), V(s * .118, -.700, .855)], .0125, FRAME, .08)
    for p, size in ((V(s * .105, .300, .985), .0165), (V(s * .122, .100, .830), .012), (V(s * .118, -.200, .770), .0165), (V(s * .118, -.700, .857), .0125)):
        weld(p, size)
    box(V(s * .114, -.205, .600), (.022, .110, .330), CASEMETAL, .010)
for f, u, w in ((-.480, .815, .122), (-.900, .900, .110), (-.200, .770, .118)):
    rod(V(-w, f, u), V(w, f, u), .011, FRAME)

# --- Boxer engine -------------------------------------------------------------------------
E_F, E_U = .130, .505
hull([(-.105, .505, .125, .150, .150), (-.080, .505, .142, .165, .165), (.110, .505, .150, .172, .165), (.255, .505, .146, .160, .160),
      (.300, .505, .125, .140, .145)], CASEMETAL, power=5, steps=4)
box(V(0, .055, .690), (.215, .300, .070), CASEMETAL, .020)
for k in range(5):
    box(V(0, -.045 + k * .050, .727), (.190, .010, .014), CASEMETAL, .003)
# Front cover with the alternator bulge, bolts and oil filler.
lathe(V(0, .292, .515), (0, -1, 0), [(0, .140), (.012, .140), (.018, .132), (.026, .104), (.050, .098), (.058, .086), (.060, .040), (.056, .036), (.056, .002)],
      CYLINDER, sides=64)
for k in range(10):
    a = 2 * pi * k / 10 + .2
    bolt(V(.124 * cos(a), .306, .515 + .124 * sin(a)), (0, -1, 0), .0055)
for k in range(5):
    box(V(0, .350, .475 + k * .020), (.105 - .012 * abs(k - 2), .006, .007), BLACK, .002)
# Oil pan with cooling ribs.
box(V(0, .070, .338), (.230, .330, .050), CASEMETAL, .018)
for k in range(13):
    box(V(-.096 + k * .016, .070, .312), (.0045, .300, .020), CASEMETAL, .001)
# Clutch housing and gearbox.
lathe(V(0, -.090, .505), (0, 1, 0), [(0, .160), (.030, .158), (.055, .140), (.100, .128)], CASEMETAL, sides=56)
hull([(-.170, .500, .118, .125, .120), (-.220, .495, .112, .118, .110), (-.300, .480, .085, .090, .085)], CASEMETAL, power=4.5, steps=4)
for s in (-1, 1):
    for k in range(4):
        box(V(s * .117, -.225, .440 + k * .036), (.010, .110, .008), CASEMETAL, .002)
box(V(0, -.110, .790), (.200, .250, .120), BLACK, .030)           # airbox


def cylinder(s):
    """One side of the boxer; the left cylinder sits a little further forward."""
    f, u = E_F - s * .018, E_U
    lathe(V(s * .130, f, u), (s, 0, 0), [(0, .112), (.012, .112), (.018, .098), (.022, .080)], CASEMETAL, sides=48)
    rod(V(s * .145, f, u), V(s * .280, f, u), .080, CYLINDER, sides=40)
    for k in range(9):
        x = .1605 + k * .0118
        rad = .113 if k % 8 else .106
        lathe(V(s * x, f, u), (1, 0, 0), [(-.0015, .079), (-.0010, rad), (.0010, rad), (.0015, .079)], CYLINDER, sides=48, closed=True)
    # Head: block with vertical fins above and below, exhaust and inlet ports.
    box(V(s * .303, f, u), (.082, .216, .196), CYLINDER, .022)
    for k in range(10):
        p = f - .090 + k * .020
        box(V(s * .303, p, u), (.076, .0042, .230), CYLINDER, .001)
    # Two-valve-look cover: bronze, with a dark guard and bolts.
    rings = []
    for x, grow in ((.342, 1.0), (.378, 1.0), (.400, .965), (.416, .87), (.425, .68), (.428, .30)):
        ring = []
        for j in range(48):
            q = 2 * pi * j / 48
            c, d = cos(q), sin(q)
            ring.append(V(s * x, f + .113 * grow * abs(c) ** .5 * (1 if c > 0 else -1), u + .101 * grow * abs(d) ** .5 * (1 if d > 0 else -1)))
        rings.append(ring)
    loft(rings, COVER)
    box(V(s * .343, f, u), (.007, .238, .214), BLACK, .003)                     # gasket flange
    for a in (-1, 1):
        box(V(s * .417, f + a * .046, u), (.028, .015, .128), COVER, .006)
        for b in (-1, 1):
            lathe(V(s * .390, f + a * .086, u + b * .074), (s, 0, 0), [(0, .014), (.012, .013), (.014, .009)], COVER, sides=20)
            bolt(V(s * .403, f + a * .086, u + b * .074), (s, 0, 0), .006)
    # Plug lead, injector and inlet with throttle body.
    lathe(V(s * .318, f + .020, u + .098), (0, -.1, 1), [(0, .013), (.030, .012), (.036, .017), (.060, .015), (.072, .006)], BLACK, sides=18)
    sweep(bend([V(s * .318, f + .013, u + .168), V(s * .270, f + .010, u + .205), V(s * .150, f + .020, u + .215)], .05, .02), .0042, STRIPE, sides=8)
    pipe([V(s * .285, f - .075, u + .045), V(s * .275, f - .135, u + .080), V(s * .215, f - .185, u + .165), V(s * .110, f - .205, u + .235)], .027, BLACK, .08, sides=20)
    d = (V(s * .215, f - .185, u + .165) - V(s * .275, f - .135, u + .080)).normalized()
    p = V(s * .262, f - .146, u + .098)
    lathe(p, d, [(0, .030), (.004, .035), (.012, .035), (.014, .032), (.046, .032), (.048, .035), (.056, .035), (.060, .030)], CYLINDER, sides=32)
    lathe(p + d * .030, (s, 0, 0), [(0, .010), (.040, .012), (.048, .012), (.050, .004)], BLACK, sides=20)
    # Header pipe, sweeping forward and under the engine.
    pipe([V(s * .300, f + .080, u - .060), V(s * .298, f + .168, u - .090), V(s * .262, f + .190, u - .165), V(s * .165, f + .080, .287),
          V(s * .080, -.030, .272), V(s * .055, -.130, .285)], .0205, EXHAUST, .09, sides=20)
    lathe(V(s * .300, f + .100, u - .062), (0, -1, -.3), [(0, .032), (.008, .032), (.010, .024)], STEEL, sides=6)


mirrored(cylinder)
# Collector, link pipe and slim silencer on the left; the shaft drive is on the right.
hull([(-.110, .290, .075, .032, .030), (-.140, .290, .105, .042, .036), (-.270, .295, .105, .044, .036), (-.310, .300, .070, .034, .030)], EXHAUST, power=3.2, steps=4)
pipe([V(-.050, -.300, .302), V(-.130, -.385, .330), V(-.178, -.470, .425), V(-.196, -.560, .492)], .0235, EXHAUST, .09, sides=22)
tail = V(-.206, -1.050, .600) - V(-.196, -.560, .492)
silencer = [(0, .024), (.035, .042), (.055, .056), (.370, .058), (.395, .055), (.430, .040), (.436, .030), (.420, .026), (.415, .002)]
lathe(V(-.196, -.560, .492), tail, silencer, CYLINDER, sides=48)
for t in (.075, .350):
    lathe(V(-.196, -.560, .492) + tail.normalized() * t, tail, [(0, .0585), (0, .0615), (.012, .0615), (.012, .0585)], BLACK, sides=48, closed=True)
lathe(V(-.196, -.560, .492) + tail.normalized() * .398, tail, [(0, .0555), (.012, .0560), (.034, .0420), (.040, .0320)], BLACK, sides=40)
for k in range(4):
    box(V(-.256, -.700 - k * .034, .523 + k * .0075), (.005, .022, .046), BLACK, .002, tilt(-12))

# --- Shaft drive, swingarm and rear shock ---------------------------------------------------
part('suspension_R_arm', V(0, -.245, .420), V(0, RF, .420))
sweep(bend([V(.098, -.225, .462), V(.112, -.360, .448), V(.126, -.560, .405), V(.128, -.700, .368)], .12, .03),
      lambda t: .058 - .012 * t, CASEMETAL, sides=28)
for k in range(5):
    lathe(V(.099, -.205 - k * .011, .464 - k * .001), (0, 1, 0), [(0, .056), (.0055, .066), (.011, .056)], BLACK, sides=32, closed=False)
lathe(V(.060, -.245, .462), (1, 0, 0), [(0, .030), (0, .052), (.100, .052), (.106, .040), (.107, .002)], CASEMETAL, sides=36)
rod(V(.112, -.275, .345), V(.126, -.700, .268), .0125, CASEMETAL, sides=18)          # torque arm
for p in (V(.112, -.275, .345), V(.126, -.700, .268)):
    rod(p - V(.020, 0, 0), p + V(.020, 0, 0), .018, BLACK, sides=20)
part('suspension_R_hub', V(0, RF, RU))
lathe(V(.074, RF, RU), (1, 0, 0), [(0, .060), (.004, .102), (.020, .110), (.052, .112), (.070, .100), (.084, .070), (.090, .064), (.094, .030), (.095, .002)], CASEMETAL, sides=64)
for k in range(8):
    a = 2 * pi * k / 8 + .2
    bolt(V(.146, RF + .088 * cos(a), RU + .088 * sin(a)), (1, 0, 0), .006)
for k in range(6):
    a = radians(200 + k * 24)
    box(V(.118, RF - .110 * cos(a) * -1, RU + .110 * sin(a)), (.040, .008, .010), CASEMETAL, .002, Matrix.Rotation(a, 3, 'X'))
box(V(.090, -.665, .435), (.056, .105, .060), CASEMETAL, .013, tilt(-38))
part('suspension_R_shock', V(.010, -.265, .860), V(.010, -.265, .860 - .370 / ((.430 - .245) / (-RF - .245))))
foot, eye = V(.010, -.430, .490), V(.010, -.265, .860)
rod(foot, eye, .011, CYLINDER, sides=18)
d = (eye - foot).normalized()
rod(foot + d * .19, eye - d * .02, .026, FORKTUBE, sides=28)
spring(foot + d * .035, foot + d * .270, .043, 6, .0062)
for t in (.030, .268):
    lathe(foot + d * t, d, [(0, .036), (.004, .052), (.012, .052), (.016, .036)], BLACK, sides=32)
for p in (foot, eye):
    rod(p - V(.026, 0, 0), p + V(.026, 0, 0), .017, BLACK, sides=20)
part(None)
rod(V(.045, -.300, .800), V(.045, -.440, .770), .021, FORKTUBE, sides=24)              # remote reservoir
# Inner mudguard over the rear wheel.
rings = []
for k in range(29):
    a = radians(58 + 100 * k / 28)
    rad = layout.REAR_RADIUS + .050
    outer = [V(-.100 + .200 * j / 12, RF + (rad - .040 * abs(-1 + j / 6) ** 3) * cos(a), RU + (rad - .040 * abs(-1 + j / 6) ** 3) * sin(a)) for j in range(13)]
    inner = [V(.098 - .196 * j / 12, RF + (rad - .004 - .040 * abs(-1 + j / 6) ** 3) * cos(a), RU + (rad - .004 - .040 * abs(-1 + j / 6) ** 3) * sin(a)) for j in range(13)]
    rings.append(outer + inner)
loft(rings, BLACK)

# --- Tank, side panels, seat ------------------------------------------------------------------
def tank_paint(angle, t):
    away = abs((angle - .25 + .5) % 1 - .5)        # 0 on the ridge, .25 at the sides
    if angle > .5 and away > .285:
        return BLACK
    if .035 < away < .050 and t < .86:
        return STRIPE
    if away <= .035 and t < .90:
        return SIDE
    return TANK


hull([(.485, 1.000, .105, .040, .060), (.455, 1.002, .150, .075, .095), (.375, 1.000, .205, .118, .140), (.250, .992, .244, .146, .165),
      (.110, .975, .250, .160, .165), (-.020, .950, .222, .158, .140), (-.130, .915, .168, .124, .110), (-.225, .885, .128, .062, .090),
      (-.290, .870, .112, .024, .070)], tank_paint, power=2.45, sides=100, steps=9)
lathe(V(0, .115, 1.131), (0, .06, 1), [(0, .046), (.004, .046), (.007, .041), (.008, .020), (.006, .002)], CASEMETAL, sides=48)
for k in range(6):
    a = 2 * pi * k / 6
    bolt(V(.040 * cos(a), .115 + .040 * sin(a), 1.1385), (0, .06, 1), .0032)
for s in (-1, 1):
    # Shrouds: painted wing above, dark louvred wing below, orange edge between.
    def flank(f, u):
        return .272 - .42 * max(0, f - .20) ** 2 - .55 * max(0, .16 - f) ** 2 - 1.5 * max(0, u - .93) ** 2 - .35 * max(0, .80 - u) ** 1.5

    wing = [(.655, 1.000), (.520, 1.062), (.300, 1.030), (.030, .905), (.060, .858), (.330, .858), (.520, .905)]
    plate(s, wing, flank, STRIPE, out=-.004, scale=1.012, move=(.004, -.012))
    plate(s, wing, flank, TANK)
    lower = [(.560, .895), (.330, .846), (.060, .846), (.130, .745), (.300, .672), (.440, .735)]
    plate(s, lower, flank, SIDE, out=-.012)
    for k in range(4):
        slot = [(.440 - k * .055, .842 - k * .004), (.418 - k * .055, .842 - k * .004), (.372 - k * .055, .765 - k * .008), (.394 - k * .055, .765 - k * .008)]
        plate(s, slot, flank, BLACK, .003, .006, -.009, edge=.002)
    # Oil cooler behind the shroud.
    box(V(s * .165, .430, .800), (.090, .030, .200), BLACK, .006)
    for k in range(12):
        box(V(s * .165, .447, .712 + k * .016), (.084, .005, .0035), CYLINDER, .001)
    # Side cover below the seat.
    def cover(f, u):
        return .158 - .10 * max(0, -.30 - f) - .5 * max(0, u - .80) ** 1.6

    plate(s, [(-.075, .868), (-.430, .850), (-.545, .846), (-.380, .752), (-.150, .712)], cover, TANK, corner=.030)
    plate(s, [(-.130, .800), (-.330, .800), (-.300, .768), (-.165, .748)], cover, SIDE, .003, .014, .002, edge=.002)
    bolt(V(s * .158, -.112, .838), (s, 0, 0), .006)


def seat_paint(angle, t):
    away = abs((angle - .25 + .5) % 1 - .5)
    return INSERT if away < .155 and .08 < t < .92 else FABRIC


hull([(-.215, .862, .085, .030, .050), (-.260, .850, .112, .034, .055), (-.360, .838, .150, .038, .060), (-.480, .845, .172, .040, .060),
      (-.560, .872, .160, .052, .070), (-.592, .888, .120, .040, .060)], seat_paint, power=3.0, sides=72, steps=8)
hull([(-.575, .900, .110, .032, .060), (-.610, .905, .145, .044, .060), (-.720, .915, .150, .046, .055), (-.840, .925, .128, .042, .050),
      (-.885, .925, .095, .022, .040)], seat_paint, power=3.0, sides=72, steps=8)
for f, w, u in ((-.330, .128, .8775), (-.400, .146, .8785), (-.470, .154, .8855), (-.670, .134, .9595), (-.740, .132, .9640), (-.810, .122, .9665)):
    sweep([V(w * q, f, u - .034 * abs(q) ** 3.2) for q in [-1 + k / 8 for k in range(17)]], .0022, BLACK, sides=6)

# --- Fairing, beak, lamps, windscreen, instruments ------------------------------------------------
def beak_paint(angle, t):
    away = abs((angle - .25 + .5) % 1 - .5)
    if angle > .5 and away > .27:
        return BLACK
    if away < .040 and t > .10:
        return SIDE
    return TANK


hull([(.470, 1.060, .150, .055, .060), (.560, 1.062, .148, .050, .062), (.660, 1.050, .132, .036, .050), (.760, 1.026, .112, .025, .036),
      (.860, .998, .088, .016, .024), (.940, .972, .064, .010, .015), (.975, .960, .038, .006, .009)], beak_paint, power=2.5, sides=64, steps=8)
# Lamp housing with two round projector lamps and a stone guard.
hull([(.530, 1.165, .135, .070, .080), (.600, 1.168, .145, .078, .082), (.660, 1.160, .140, .068, .074), (.688, 1.158, .125, .056, .062)], BLACK, power=3.6, steps=5)


def lamp(centre, radius, material=BLACK):
    c, d = Vector(centre), Vector((0, -1, 0))
    lathe(c - d * .060, d, [(0, radius * .55), (.030, radius * 1.02), (.060, radius * 1.08), (.066, radius * 1.02), (.064, radius * .93)], material, sides=48)
    lathe(c, d, [(.000, radius * .94), (.006, radius * .92), (.013, radius * .62), (.016, radius * .02)], GLASS, sides=48)
    lathe(c + d * .0125, d, [(0, radius * .62), (.0035, radius * .60), (.0040, radius * .46), (.001, radius * .44)], CASEMETAL, sides=40)


for s in (-1, 1):
    lamp(V(s * .062, .692, 1.160), .050)
    lathe(V(s * .062, .696, 1.160), (0, -1, 0), [(0, .052), (0, .056), (.006, .056), (.006, .052)], STRIPE, sides=48, closed=True)
for k in range(5):
    x = -.110 + k * .055
    rod(V(x, .724, 1.098), V(x, .724, 1.222), .0026, BLACK, sides=8)
for u in (1.098, 1.160, 1.222):
    pipe([V(-.128, .690, u), V(-.118, .724, u), V(.118, .724, u), V(.128, .690, u)], .0032, BLACK, .02, sides=8)
# Screen: one curved transparent sheet.
rings = []
for k in range(21):
    t = k / 20
    w = .158 * (1 - .10 * t) * (1 - .30 * max(0, t - .72) ** 1.5 * 4)
    f = .640 - .165 * t - .030 * t * t
    u = 1.205 + .300 * t
    rings.append([V(w * q, f - .085 * q * q - .012 * abs(q) ** 4, u - .030 * q * q * t) for q in [-1 + j / 12 for j in range(25)]])
points = [p for ring in rings for p in ring]
emit(points, [(i * 25 + j, i * 25 + j + 1, (i + 1) * 25 + j + 1, (i + 1) * 25 + j) for i in range(20) for j in range(24)], SCREEN)
edge = [ring[0] for ring in rings] + rings[-1][1:-1] + [ring[-1] for ring in reversed(rings)]
sweep(edge, .0032, BLACK, sides=8)
for s in (-1, 1):
    rod(V(s * .105, .560, 1.190), V(s * .096, .515, 1.400), .0060, BLACK, sides=12)
    for t in (.25, .80):
        p = V(s * .105, .560, 1.190).lerp(V(s * .096, .515, 1.400), t)
        rod(p, p + V(0, .030, .004), .0045, BLACK, sides=10)
        bolt(p + V(0, .034, .004), (0, -1, 0), .0055)
    rod(V(s * .105, .560, 1.190), V(s * .070, .470, 1.090), .0085, FRAME, sides=12)
    # Indicators beside the lamps.
    rod(V(s * .130, .610, 1.115), V(s * .205, .600, 1.108), .0055, BLACK, sides=10)
    pillow(V(s * .222, .602, 1.108), (.056, .034, .026), BLACK, power=4)
    pillow(V(s * .222, .613, 1.108), (.050, .020, .021), AMBER, power=4)
lean = tilt(-32)
box(V(0, .505, 1.262), (.190, .016, .112), BLACK, .007, lean)                      # colour display
box(V(0, .4965, 1.2675), (.172, .003, .096), DIAL, .001, lean)
for k in range(9):
    a = radians(205 - 230 * k / 8)
    p = V(0, .505, 1.262) + lean @ Vector((-.040 + .032 * cos(a), .0128, .006 + .032 * sin(a)))
    box(p, (.0028, .001, .008), MARK if k < 7 else FIRE, 0, lean @ Matrix.Rotation(-a + pi / 2, 3, 'Y'), segments=1)
for k in range(4):
    box(V(0, .505, 1.262) + lean @ Vector((.045, .0128, .024 - k * .017)), (.052 - .010 * (k % 2), .001, .006), AMBER if k == 1 else MARK, 0, lean, segments=1)
rod(V(-.100, .528, 1.345), V(.100, .528, 1.345), .0060, BLACK, sides=12)
box(V(0, .512, 1.362), (.128, .018, .082), BLACK, .008, tilt(-20))                    # navigation device
box(V(0, .5025, 1.3645), (.110, .003, .066), DIAL, .001, tilt(-20))
for a, b in (((-.040, -.020), (-.012, .004)), ((-.012, .004), (.010, -.006)), ((.010, -.006), (.036, .022))):
    base = V(0, .512, 1.362)
    turn = tilt(-20)
    rod(base + turn @ Vector((a[0], .0115, a[1])), base + turn @ Vector((b[0], .0115, b[1])), .0014, STRIPE, sides=6, step=1)

# --- Crash bars, skid plate, pegs, stand --------------------------------------------------------------
def guards(s):
    size = .0128
    pipe([V(s * .110, .325, .375), V(s * .235, .385, .360), V(s * .430, .320, .372), V(s * .466, .245, .385), V(s * .466, .040, .385),
          V(s * .400, -.030, .368), V(s * .125, -.110, .372)], size, BLACK, .06)
    pipe([V(s * .466, .205, .385), V(s * .460, .300, .560), V(s * .345, .400, .690), V(s * .262, .470, .800), V(s * .125, .420, .840)], size, BLACK, .07)
    pipe([V(s * .345, .400, .690), V(s * .225, .400, .660), V(s * .120, .325, .620)], size * .9, BLACK, .05)
    weld(V(s * .466, .205, .385), size, BLACK)
    weld(V(s * .345, .400, .690), size, BLACK)
    pillow(V(s * .469, .130, .384), (.030, .110, .038), BLACK, power=4)                   # slider
    # Additional lamp on the bar.
    rod(V(s * .300, .438, .745), V(s * .312, .470, .752), .010, BLACK, sides=12)
    lamp(V(s * .315, .505, .752), .036)
    # Foot peg with teeth and hanger, heel plate.
    x, f, u = layout.PEG
    pipe([V(s * .118, -.235, .505), V(s * .150, -.215, .420), V(s * .172, f, u - .004)], .012, CASEMETAL, .05)
    box(V(s * x, f, u), (.108, .050, .016), CASEMETAL, .005)
    for k in range(6):
        for a in (-1, 1):
            box(V(s * (x - .046 + k * .0184), f + a * .021, u + .011), (.007, .006, .009), CASEMETAL, .001, segments=1)
    box(V(s * .180, -.265, .455), (.005, .080, .105), CASEMETAL, .003, tilt(12))
    # The passenger's, folded out.
    x, f, u = layout.REAR_PEG
    pipe([V(s * .112, -.470, .690), V(s * .150, -.415, .580), V(s * .158, f, u - .003)], .0105, CASEMETAL, .05)
    box(V(s * x, f, u), (.096, .042, .015), CASEMETAL, .005)
    for k in range(5):
        for a in (-1, 1):
            box(V(s * (x - .037 + k * .0184), f + a * .017, u + .0105), (.007, .006, .008), CASEMETAL, .001, segments=1)


mirrored(guards)
rod(V(.150, -.100, .385), V(.225, .015, .372), .0065, CASEMETAL, sides=12)                   # brake pedal
box(V(.232, .022, .377), (.050, .030, .010), CASEMETAL, .003)
rod(V(-.140, -.100, .385), V(-.200, -.010, .395), .0060, CASEMETAL, sides=12)                # gear lever
rod(V(-.195, -.010, .395), V(-.240, -.010, .396), .0095, BLACK, sides=16)
for s in (-1, 1):
    panel(([V(s * .150, .250, .232), V(s * .150, -.200, .238), V(s * .172, -.200, .292), V(s * .172, .255, .290)] if s > 0 else
           [V(s * .150, -.200, .238), V(s * .150, .250, .232), V(s * .172, .255, .290), V(s * .172, -.200, .292)]), LUGGAGE, .004, cuts=6)
panel([V(-.150, .250, .232), V(.150, .250, .232), V(.150, -.200, .238), V(-.150, -.200, .238)][::-1], LUGGAGE, .004, cuts=8)
panel([V(-.150, .250, .232), V(.150, .250, .232), V(.128, .400, .345), V(-.128, .400, .345)], LUGGAGE, .004, crown=.004, cuts=8)
panel([V(-.128, .400, .345), V(.128, .400, .345), V(.105, .425, .420), V(-.105, .425, .420)], LUGGAGE, .004, cuts=6)
for k in range(5):
    x = -.090 + k * .045
    box(V(x, .327, .2835), (.012, .150, .006), LUGGAGE, .002, tilt(37))
    box(V(x, .020, .2300), (.012, .380, .006), LUGGAGE, .002)
pipe([V(-.120, -.150, .300), V(-.165, -.270, .262), V(-.180, -.480, .262)], .0105, FRAME, .05)     # side stand, folded
box(V(-.180, -.500, .256), (.040, .070, .012), FRAME, .004)

# --- Tail, rack and luggage ------------------------------------------------------------------------------
hull([(-.560, .845, .105, .035, .040), (-.760, .872, .112, .036, .040), (-.940, .900, .100, .034, .036), (-1.020, .910, .080, .026, .028)], BLACK, power=3.4, steps=5)
box(V(0, -1.028, .910), (.130, .022, .036), RED, .008)
box(V(0, -1.020, .910), (.146, .020, .050), BLACK, .010)
for s in (-1, 1):
    rod(V(s * .070, -.995, .890), V(s * .150, -1.005, .880), .0055, BLACK, sides=10)
    pillow(V(s * .166, -1.008, .880), (.052, .032, .026), AMBER, power=4)
pipe([V(-.040, -1.000, .880), V(-.045, -1.075, .740), V(-.045, -1.110, .640)], .0075, BLACK, .05, sides=12)
pipe([V(.040, -1.000, .880), V(.045, -1.075, .740), V(.045, -1.110, .640)], .0075, BLACK, .05, sides=12)
box(V(0, -1.098, .690), (.190, .006, .150), BLACK, .004, tilt(-17))
box(V(0, -1.080, .775), (.034, .014, .018), RED, .004, tilt(-17))
# Luggage rack.
for s in (-1, 1):
    pipe([V(s * .110, -.700, .900), V(s * .165, -.760, .985), V(s * .165, -1.070, .985), V(0, -1.095, .985)], .0085, BLACK, .05, sides=12)
    rod(V(s * .105, -.940, .905), V(s * .160, -.960, .982), .0085, BLACK, sides=12)
box(V(0, -.930, .990), (.300, .270, .006), LUGGAGE, .003)
for k in range(5):
    box(V(-.112 + k * .056, -.930, .9945), (.016, .235, .004), BLACK, .001)
roll(V(-.285, -.935, 1.104), V(.285, -.935, 1.104), .108, TAN)
roll(V(-.235, -.965, 1.276), V(.235, -.965, 1.276), .072, GREEN)     # on top, so that the rear cushion is free
for s in (-1, 1):
    strap([V(s * .125, -1.062, .990), V(s * .125, -1.050, 1.100), V(s * .125, -1.046, 1.280), V(s * .125, -.965, 1.356), V(s * .125, -.884, 1.280), V(s * .125, -.818, 1.110), V(s * .125, -.812, .990)],
          .026, BELT)


def pannier(s):
    """Aluminium case with chamfered lower corners, lid, ribs and latches."""
    x0, x1 = .268, .480
    outline = [(-.505, .850), (-.940, .850), (-.940, .600), (-.880, .500), (-.560, .500), (-.505, .570)]

    def slab(outer, inset, u_low, u_high, a, b, material, corner=.028):
        points = [Vector((0, -f, u)) for f, u in outer]
        middle = sum(points, Vector()) / len(points)
        ring = []
        n = len(points)
        for i in range(n):
            p, before, after = points[i], points[i - 1], points[(i + 1) % n]
            for k in range(5):
                t = k / 4
                start, end = p + (before - p).normalized() * corner, p + (after - p).normalized() * corner
                ring.append((1 - t) ** 2 * start + 2 * t * (1 - t) * p + t * t * end)
        rings = []
        for x, shrink in ((a, inset), (a + .006, 0), (b - .010, 0), (b - .003, inset * .6), (b, inset * 1.6)):
            rings.append([Vector((s * x, q.y + (middle.y - q.y) * shrink, min(u_high, max(u_low, q.z + (middle.z - q.z) * shrink)))) for q in ring])
        loft(rings, material)

    slab(outline, .022, 0, .772, x0, x1, LUGGAGE)
    slab([(-.500, .862), (-.945, .862), (-.945, .778), (-.500, .778)], .020, 0, 9, x0 - .003, x1 + .004, LUGGAGE)
    # Pressed ribs, corner guards, latches, handle, hinge.
    for u in (.590, .645, .700):
        box(V(s * x1, -.722, u), (.007, .330 if u > .6 else .290, .014), LUGGAGE, .003)
    for f, u, angle in ((-.940, .805, 0), (-.505, .805, 0)):
        box(V(s * (x1 - .026), f, u), (.066, .012, .096), BLACK, .004)
    for f in (-.620, -.830):
        box(V(s * (x1 + .003), f, .772), (.008, .034, .062), BLACK, .003)
        box(V(s * (x1 + .006), f, .786), (.005, .018, .030), STEEL, .002)
    pipe([V(s * .374, -.640, .866), V(s * .374, -.655, .892), V(s * .374, -.790, .892), V(s * .374, -.805, .866)], .0075, BLACK, .02, sides=10)
    strap([V(s * (x1 + .008), -.560, .560), V(s * (x1 + .009), -.560, .870), V(s * .374, -.560, .872), V(s * .262, -.560, .868)], .020, BELT, side=(0, 1, 0))
    # Carrier.
    pipe([V(s * .120, -.480, .815), V(s * .245, -.540, .800), V(s * .250, -.900, .800), V(s * .112, -.930, .895)], .0085, BLACK, .05, sides=12)
    pipe([V(s * .250, -.560, .800), V(s * .250, -.590, .560), V(s * .250, -.860, .560), V(s * .250, -.890, .800)], .0085, BLACK, .05, sides=12)
    # Bottle in front of the case: fuel right, water left.
    p = V(s * .330, -.470, .560)
    material = FIRE if s > 0 else CYLINDER
    lathe(p, (0, 0, 1), [(0, .034), (.006, .040), (.170, .040), (.192, .030), (.202, .018), (.204, .021), (.226, .021), (.228, .004)], material, sides=36)
    for t in (.045, .135):
        lathe(p + V(0, 0, t), (0, 0, 1), [(0, .0405), (0, .044), (.016, .044), (.016, .0405)], BLACK, sides=36, closed=True)
        rod(p + V(0, -.040, t + .008), V(s * .330, -.512, .560 + t + .008), .008, BLACK, sides=10)


mirrored(pannier)

# --- Merge, shade, bake ----------------------------------------------------------------------------------------
MATERIALS[SCREEN] = ((.20, .26, .28), .08, .0, .0, 0)
asset = collection('AOWIS motorbike')
root = empty(asset, 'motorbike', Vector())
head = V(0, *layout.STEERING_HEAD)
centres = {CHASSIS: Vector(), STEER: head, FORK: leg(0, .655), FRONT: V(0, FF, FU), REAR: V(0, RF, RU)}
nodes = {CHASSIS: empty(asset, '00 CHASSIS | origin at ground center', Vector(), root)}
nodes[STEER] = empty(asset, STEER, centres[STEER], nodes[CHASSIS])
nodes[FORK] = empty(asset, FORK, centres[FORK], nodes[STEER])
nodes[FRONT] = empty(asset, FRONT, centres[FRONT], nodes[FORK])
nodes[REAR] = empty(asset, REAR, centres[REAR], nodes[CHASSIS])
suspension_nodes(asset, nodes, centres, root)
objects = bake(asset, nodes, centres, {FRONT, REAR}, args.occlusion_rays)
# The windscreen is a plain tinted, transparent colour.
for _, name, o in objects:
    if name == SCREEN:
        glass = bpy.data.materials.new(SCREEN + ' ')
        glass.use_nodes = True
        shader = glass.node_tree.nodes.get('Principled BSDF')
        shader.inputs['Base Color'].default_value = (.30, .38, .40, 1)
        shader.inputs['Alpha'].default_value = .30
        shader.inputs['Roughness'].default_value = .08
        glass.blend_method = 'BLEND'
        glass.use_backface_culling = False
        o.data.materials[0] = glass
studio, cameras = render_studio(args.samples, [('front', (3.6, -5.0, 2.3), (0, 0, .74), 2.75), ('rear', (-3.4, 4.8, 2.5), (0, 0, .74), 2.75),
                                               ('side', (-8, 0, .8), (0, 0, .76), 2.7), ('preview', (4.4, -5.0, 2.3), (0, .02, .72), 2.45)])
lows, highs, triangles = export(asset, root, objects, centres, OUT / 'motorbike.glb')
metadata = {
    'asset': 'AOWIS Expedition Motorbike', 'units': 'metres', 'gltf_axes': '+Y up, +Z forward, +X right',
    'origin': 'ground plane at mid-wheelbase', 'wheelbase_m': FF - RF,
    'rider_eye_gltf_m': [layout.EYE[0], layout.EYE[2], layout.EYE[1]],
    'verified_dimensions_width_height_length_m': [round(h - l, 4) for l, h in zip(lows, highs)],
    'verified_bounds_min_m': [round(v, 4) for v in lows], 'verified_bounds_max_m': [round(v, 4) for v in highs],
    'verified_triangles': triangles,
}
(OUT / 'metadata.json').write_text(json.dumps(metadata, indent=2) + '\n')
heavy = sorted(((len(o.data.loop_triangles), o.name) for _, _, o in objects), reverse=True)
print('EXPORTED', triangles, 'triangles', metadata['verified_bounds_min_m'], metadata['verified_bounds_max_m'], heavy[:10], flush=True)
if not args.no_render:
    render_views(studio, cameras, ['front', 'rear', 'side'] if args.view == 'all' else [args.view], OUT)
