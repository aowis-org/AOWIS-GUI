"""Seated, helmeted desert buggy driver in the buggy's own model coordinates
(positions from desert_buggy_layout.py, figure from vehicle_person.py).
Run: blender -b -P tools/vehicle-models/generate_desert_buggy_driver.py -- assets/vehicles/desert-buggy-driver.glb
"""
import sys
from math import cos, radians, sin
from pathlib import Path

import bmesh
from mathutils import Matrix, Vector
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parent))
import desert_buggy_layout as layout
from vehicle_person import Hand, Pose, build

X = -layout.SEAT_X


def V(x, f, u):
    return Vector((X + x, -f, u))


HANDS = {}
column = Vector((0, -layout.STEERING_LEAN[0], layout.STEERING_LEAN[1])).normalized()
wheel_up = column.cross(Vector((1, 0, 0))).normalized()
if wheel_up.z < 0:
    wheel_up = -wheel_up
wheel_centre = V(0, layout.STEERING_F, layout.STEERING_U)
for s in (-1, 1):
    angle = radians(12)
    position = wheel_centre + layout.STEERING_RADIUS * (Vector((s * cos(angle), 0, 0)) + wheel_up * sin(angle)) + column * .012
    radial = (position - column * .012 - wheel_centre).normalized()
    along = column.cross(radial).normalized()
    HANDS[s] = Hand(position, column, radial, along, 1 if along.z > 0 else -1)


def harness(jacket, band, add, WEB, METAL):
    """Belts worn over the jacket, following its surface."""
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


build(Pose(
    hands=HANDS,
    torso=[(0, layout.HIP[1] - .005, layout.HIP[2] + .03), (0, -.150, .83), (0, -.200, .985), (0, -.243, 1.115), (0, -.262, 1.215)],
    collar=(.10, -.255, 1.150), throat=(0, -.262, 1.185),
    hip=layout.HIP, knee=layout.KNEE, ankle=layout.ANKLE, toe=(.085, layout.PEDAL_F - .015, layout.PEDAL_U + .050),
    shoulder=layout.SHOULDER, elbow=layout.ELBOW, head=layout.HEAD, x=X,
    shift=Vector((0, -layout.COCKPIT_F, layout.COCKPIT_U))),
    sys.argv[sys.argv.index('--') + 1], harness)
