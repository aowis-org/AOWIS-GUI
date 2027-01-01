"""Positions of the motorbike and of whoever rides it: (right, forward, up) in metres,
for the right side; origin on the ground halfway between the axles. Axles, steering
head and rake belong to the physics rig (mapGlobeMotorbikeWheelRig() and
MapGlobeMotorbikeEye in AOWIS-GUI-Render), whose mapGlobeSeat() has grips, pegs and hips."""

FRONT_AXLE, FRONT_RADIUS = (.805, .365), .363
REAR_AXLE, REAR_RADIUS = (-.795, .349), .347
STEERING_HEAD = (.418, 1.145)
RAKE = (-.431, .902)            # (forward, up) direction up the fork

GRIP = (.400, .270, 1.200)
GRIP_OUTER = (.462, .250, 1.196)
PEG = (.235, -.195, .355)
REAR_PEG = (.215, -.350, .495)  # of the passenger
SEAT_TOP = .880

HIP = (.095, -.400, .960)
REAR_HIP = (.095, -.690, 1.045)
EYE = (0, -.145, 1.640)
