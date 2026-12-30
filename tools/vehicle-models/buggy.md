# AOWIS Desert Expedition Buggy

Original, unarmed expedition buggy in `assets/vehicles/buggy.glb`. The
preview is a studio render of that model, cropped to the existing
480 × 400 HUD image size. The separate `buggy-driver.glb` is a seated
driver dummy authored in the same model coordinates. Qt registers
all three resources under `:/vehicles/`.

Metres; +Y up, +Z forward, +X right; origin on the ground halfway
between axles. Four independently transformable wheel nodes named
`wheel_FL`, `wheel_FR`, `wheel_RL`, `wheel_RR`. Nominal wheelbase
2.60 m; front/rear track 1.83/1.94 m. Actual dimensions and measured
radii are in `buggy_metadata.json`. The spare wheel is static.
The original design is not a measured replica or manufacturing model.

Regenerate using Blender, from the GUI repository root:

```bash
blender -b -t 8 -P tools/vehicle-models/generate_expedition_buggy.py -- --output-dir /tmp/aowis-buggy --no-render
cp /tmp/aowis-buggy/aowis_desert_expedition_buggy.glb assets/vehicles/buggy.glb
blender -b -P tools/vehicle-models/generate_buggy_driver.py -- "$(pwd)/assets/vehicles/buggy-driver.glb"
python3 tools/vehicle-models/validate_buggy_glb.py assets/vehicles/buggy.glb
```

The written standalone GLB has no required extensions and no preview
studio geometry. The initial model has 192,736 triangles and 83 material/
assembly primitives. The GUI asset test verifies the loading, rig and
preview image. The physics model and camera integration live in
AOWIS-GUI-Render. The driver has a fixed pose. The four wheels are
independently steered and spun and move with the simulated suspension; arms,
hubs, shafts, tie rods, springs and rear mudguards follow them as nodes named
`suspension_<wheel>_<part>` (see "Buggies" in Render's
`docs/host-integration.md`).
