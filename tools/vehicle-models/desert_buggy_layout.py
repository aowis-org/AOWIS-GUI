"""Positions shared by the desert buggy and its driver, in metres. (right, forward, up)
unless noted; origin on the ground halfway between the axles. The camera eye
(MapGlobeDesertBuggyEye) and wheel rig in AOWIS-GUI-Render use the same numbers."""

HALF_WHEELBASE = 1.42
HALF_TRACK = .90
FRONT_RADIUS, FRONT_WIDTH = .380, .240
REAR_RADIUS, REAR_WIDTH = .420, .310

# Seats, controls and driver are given in cockpit coordinates; their origin sits
# this far forward and up in the vehicle.
COCKPIT_F, COCKPIT_U = -.22, -.125

SEAT_X = .31              # the driver sits on the left, at -SEAT_X
SEAT_F = -.02             # middle of the cushion
CUSHION_TOP = .60
SEAT_LEAN_DEG = 17.0

STEERING_F, STEERING_U = .325, 1.045
STEERING_RADIUS = .165
STEERING_LEAN = (-.90, .44)   # (forward, up) direction from the wheel to the driver
PEDAL_F, PEDAL_U = .80, .60

# A 1.78 m driver, slightly reclined.
HIP = (.095, -.115, .690)     # right is relative to the seat for the body
KNEE = (.145, .290, .845)
ANKLE = (.075, .655, .610)
SHOULDER = (.185, -.265, 1.130)
ELBOW = (.265, -.035, .955)
HEAD = (0, -.215, 1.400)
EYE = (-SEAT_X, -.325, 1.290)   # in the vehicle
