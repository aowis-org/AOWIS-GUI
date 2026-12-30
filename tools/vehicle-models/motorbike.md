# Expedition motorcycle
The AOWIS expedition motorcycle, a big boxer twin with shaft drive, is stored as the self-contained binary
glTF asset `assets/vehicles/motorbike.glb`, available as
`:/vehicles/motorbike.glb` through the GUI Qt resource collection. The walk-mode
vehicle chooser uses the supplied 480 × 400 PNG previews beside that asset.
The renderer loads the motorcycle separately from the SHERP but both are
placements in the same streamed Jolt world. The motorcycle uses Jolt's
MotorcycleController, two measured wheel positions, rear-wheel drive, front
steering, lean stabilization, and character collision proxies around the chassis,
wheels and handlebars. Enter on either side of a stopped bike mounts it;
Enter again after braking reserves a clear side landing and dismounts.
Forward accelerates, backward brakes and then walks the bike backwards, left/right lean and steer. Releasing throttle
gently brakes. C switches between rider-eye and terrain-aware chase camera.
The seated dummy follows the bike's physical transform only in exterior views;
the emergency seat fallback also hides it. Mount/dismount are immediate rather
than SHERP-style entrance animations. The dummy's limbs have a fixed pose;
the handlebar, front fork, and wheels are independently articulated.
The combined bike/rider mass (320 kg), spring tuning and engine settings are
provisional game controls, not manufacturer specifications.

Steering, front fork, both wheels, swingarm, drive hub and rear shock are separate
nodes. Their names are read by `mapGlobeMotorbikeWheelRig()` in Render; the parts
named `suspension_R_<part>` follow the rear wheel (see "Buggies" in Render's
`docs/host-integration.md`). The model has a 1.60 m wheelbase and 246,072 triangles;
dimensions are in `motorbike_metadata.json`. Design: finned boxer engine, crash bars,
spoked wheels, aluminium cases, luggage roll, additional lamps, navigation device. It
is our own design without brand marks, not a replica.

- `motorbike_layout.py`: axles, steering head, grips, pegs and the rider's joints
- `generate_motorbike.py`: the bike, `generate_motorbike_rider.py`: the rider
- `vehicle_kit.py`: modelling tools and baked shading, shared with the desert buggy
- `vehicle_person.py`: the helmeted figure, shared with the buggy's driver

Regenerate with Blender 4.0+ and NumPy from the GUI repository root (no external
assets):
```sh
blender -b -t 8 -P tools/vehicle-models/generate_motorbike.py -- --output-dir /tmp/aowis-motorbike --view preview --samples 96
cp /tmp/aowis-motorbike/motorbike.glb assets/vehicles/motorbike.glb
cp /tmp/aowis-motorbike/metadata.json tools/vehicle-models/motorbike_metadata.json
convert /tmp/aowis-motorbike/preview.png -resize 480x400! -strip assets/vehicles/motorbike-preview.png
blender -b -P tools/vehicle-models/generate_motorbike_rider.py -- "$(pwd)/assets/vehicles/motorbike-rider.glb"
```
The windscreen is the only transparent material (alpha blend).
