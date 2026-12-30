"""Helmeted rider in the motorbike's own model coordinates (positions from
motorbike_layout.py, figure from vehicle_person.py).
Run: blender -b -P tools/vehicle-models/generate_motorbike_rider.py -- assets/vehicles/motorbike-rider.glb
"""
import sys
from pathlib import Path

from mathutils import Vector

sys.path.insert(0, str(Path(__file__).resolve().parent))
import motorbike_layout as layout
from vehicle_person import Hand, Pose, build


def V(x, f, u):
    return Vector((x, -f, u))


HANDS = {}
for s in (-1, 1):
    x, f, u = layout.GRIP
    grip = V(s * x, f, u)
    x, f, u = layout.GRIP_OUTER
    along = (V(s * x, f, u) - grip).normalized()
    back = V(0, -.93, .16)
    back = (back - along * back.dot(along)).normalized()
    up = along.cross(back).normalized()
    if up.z < 0:
        up = -up
    HANDS[s] = Hand(grip + back * .012, back, up, along, -1)

build(Pose(
    hands=HANDS,
    torso=[(0, -.405, .990), (0, -.385, 1.105), (0, -.335, 1.240), (0, -.275, 1.370), (0, -.250, 1.455)],
    collar=(.10, -.262, 1.400), throat=(0, -.268, 1.445),
    hip=layout.HIP, knee=layout.KNEE, ankle=layout.ANKLE, toe=layout.TOE,
    shoulder=layout.SHOULDER, elbow=layout.ELBOW, head=layout.HEAD, nod=6.0),
    sys.argv[sys.argv.index('--') + 1])
