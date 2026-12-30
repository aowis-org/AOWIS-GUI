# AOWIS Desert Buggy

Original, unarmed buggy in `assets/vehicles/desert-buggy.glb`, without any
weapon or weapon mount. Its proportions follow photos of the Chenowth Desert
Patrol Vehicle (Wikimedia Commons, "Chenowth desert patrol vehicle DPV" pic1
to pic3): long, wide, blunt nose, crew low and behind the middle, low open
roof, cargo trays of expanded metal between the wheels. The raised gunner's
cage is left out. It is not a measured replica or a manufacturing model.
`desert-buggy-preview.png` is a studio render of the model
for the vehicle menu (480 × 400). `desert-buggy-driver.glb` is a separate seated
driver dummy in the same model coordinates. Qt registers all three resources
under `:/vehicles/`. The first buggy (`buggy.md`) is a separate vehicle.

Metres; +Y up, +Z forward, +X right; origin on the ground halfway between the
axles. Four independently transformable wheel nodes named `wheel_FL`,
`wheel_FR`, `wheel_RL`, `wheel_RR`. Wheelbase 2.84 m, track 1.80 m. The
actual dimensions are in `desert_buggy_metadata.json`. The spare wheel is static.

`desert_buggy_layout.py` holds the positions that both generators share: wheels,
seats, steering wheel, pedals, the driver's joints and his eye. Seats,
controls and driver are in cockpit coordinates, which `COCKPIT_F` and
`COCKPIT_U` place in the vehicle. The eye is
also `MapGlobeDesertBuggyEye` in AOWIS-GUI-Render; change both together. The
wheel positions and the collision boxes are checked and defined in
`mapGlobeBuggyWheelRig()` there.

The app draws a base colour with diffuse light only. Each material therefore
has a small colour ramp as texture: contact shading (u) and dust (v) are
baked per vertex and looked up there.

Regenerate using Blender with NumPy, from the GUI repository root:

```bash
blender -b -t 8 -P tools/vehicle-models/generate_desert_buggy.py -- --output-dir /tmp/aowis-desert-buggy --view preview --samples 96 --occlusion-rays 48
cp /tmp/aowis-desert-buggy/desert-buggy.glb assets/vehicles/desert-buggy.glb
cp /tmp/aowis-desert-buggy/metadata.json tools/vehicle-models/desert_buggy_metadata.json
convert /tmp/aowis-desert-buggy/preview.png -resize 480x400! -strip assets/vehicles/desert-buggy-preview.png
blender -b -P tools/vehicle-models/generate_desert_buggy_driver.py -- "$(pwd)/assets/vehicles/desert-buggy-driver.glb"
python3 tools/vehicle-models/validate_desert_buggy_glb.py assets/vehicles/desert-buggy.glb
```

`--view all` renders the model from several sides instead, `--driver FILE`
puts the driver in. The GLB has no required extensions, no lights and no
studio geometry; 328,664 triangles in 93 primitives. The GUI asset test
verifies the loading, the rig and the preview image. The driver has a fixed
pose. The four wheels steer, spin and move with the simulated suspension;
arms, hubs, shafts, tie rods, springs, dampers and straps follow them as
nodes named `suspension_<wheel>_<part>` (see "Buggies" in Render's
`docs/host-integration.md`).
