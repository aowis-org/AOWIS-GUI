# Expedition motorcycle
The original AOWIS expedition motorcycle is stored as the self-contained binary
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

The generator retains separately transformable steering, front suspension,
front and rear wheels, rear swingarm, and side stand. Its model is approximately
2.31 m × 0.97 m × 1.51 m, with a 1.60 m wheelbase, 207,976 triangles and 23 materials.

Regenerate the original visual model with Blender 4.3+ (no external assets):
```sh
blender -b -P tools/vehicle-models/generate_motorcycle.py -- --output-dir /tmp/aowis-motorbike --no-render
python3 tools/vehicle-models/prepare_motorbike_glb.py \
    /tmp/aowis-motorbike/aowis_expedition_motorcycle.glb assets/vehicles/motorbike.glb
```
The second step adapts the generator axes to the SHERP-compatible renderer
convention (+X right, +Y up, +Z forward) using a scene-root transform, preserving
the visual sides of the motorcycle on the globe. It also converts its smoked
windscreen to an alpha-blended material for the existing non-PBR GLB shader.
The original editable scene, cockpit and suspension pivots remain intact; no
mesh or material data is fetched externally. Only the GLB and previews are
needed at runtime.

To regenerate the separately posed chase-camera rider (all geometry is original,
no external assets):
```sh
blender -b -P tools/vehicle-models/generate_motorbike_rider.py -- assets/vehicles/motorbike-rider.glb
```
The rider GLB uses the existing motorcycle's +X right, +Y up, +Z forward
coordinates directly and is available at `:/vehicles/motorbike-rider.glb`.
