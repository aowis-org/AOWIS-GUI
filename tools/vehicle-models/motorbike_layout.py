"""Positions shared by the motorbike and its rider: (right, forward, up) in metres,
for the right side; origin on the ground halfway between the axles. Axles, steering
head and rake belong to the physics rig (mapGlobeMotorbikeWheelRig() and
MapGlobeMotorbikeEye in AOWIS-GUI-Render)."""

FRONT_AXLE, FRONT_RADIUS = (.805, .365), .363
REAR_AXLE, REAR_RADIUS = (-.795, .349), .347
STEERING_HEAD = (.418, 1.145)
RAKE = (-.431, .902)            # (forward, up) direction up the fork

GRIP = (.400, .270, 1.200)
GRIP_OUTER = (.462, .250, 1.196)
PEG = (.235, -.195, .355)
SEAT_TOP = .880

HIP = (.095, -.400, .960)
KNEE = (.236, .020, .800)
ANKLE = (.236, -.225, .468)
TOE = (.240, -.080, .408)
SHOULDER = (.185, -.250, 1.395)
ELBOW = (.338, -.030, 1.205)
HEAD = (0, -.255, 1.625)
EYE = (0, -.145, 1.640)
