"""Positions of the desert buggy and its seats, in metres. (right, forward, up)
unless noted; origin on the ground halfway between the axles. The camera eye
(MapGlobeDesertBuggyEye), wheel rig and driver's seat (mapGlobeSeat()) in
AOWIS-GUI-Render use the same numbers."""

HALF_WHEELBASE = 1.42
HALF_TRACK = .90
FRONT_RADIUS, FRONT_WIDTH = .380, .240
REAR_RADIUS, REAR_WIDTH = .420, .310

# Seats and controls are given in cockpit coordinates; their origin sits
# this far forward and up in the vehicle.
COCKPIT_F, COCKPIT_U = -.22, -.125

SEAT_X = .31              # the driver sits on the left, at -SEAT_X
SEAT_F = -.02             # middle of the cushion
CUSHION_TOP = .60
SEAT_LEAN_DEG = 17.0

STEERING_F, STEERING_U = .199, 1.106
STEERING_RADIUS = .165
STEERING_LEAN = (-.90, .44)   # (forward, up) direction from the wheel to the driver
PEDAL_F, PEDAL_U = .80, .60

EYE = (-SEAT_X, -.325, 1.290)   # in the vehicle
