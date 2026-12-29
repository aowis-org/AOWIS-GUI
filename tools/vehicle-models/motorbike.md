# Expedition motorcycle
The original AOWIS expedition motorcycle is stored as the self-contained binary
glTF asset `assets/vehicles/motorbike.glb`, available as
`:/vehicles/motorbike.glb` through the GUI Qt resource collection. The walk-mode
vehicle chooser uses the supplied 480 × 400 PNG previews beside that asset.
The renderer loads and uploads the motorcycle separately from the SHERP.
It is a parked visual vehicle: terrain placement, hillshade lighting and the
shared vehicle shadow atlas are supported. It is not yet a rideable motorcycle
and is not part of the four-wheel SHERP physics or character collision system.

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
