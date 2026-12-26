# SHERP-inspired amphibious ATV asset

The binary glTF 2.0 model at `assets/vehicles/sherp.glb` is registered
as `:/vehicles/sherp.glb` in the GUI Qt resource collection. The asset
does not require Blender or third-party files at runtime. There is no
vehicle renderer, simulation, animation or collision model in this patch.

This original, unbranded geometric interpretation of the classic
short-wheelbase SHERP Pro is intended for real-time rendering, not
engineering manufacturing. The colour scheme, approximate interior
and surface details are artistic choices. The geometry and nine small
embedded albedo images were built procedurally; no external meshes,
artwork, photographs, logos or texture files are incorporated.

## Coordinate system and structure

- Metres, glTF right-handed convention: +Y up, +Z forward, +X vehicle right.
- Root `sherp`: origin at ground level midway between the two axles.
- Actual exported maximum bounds, including guards and accessories:
  approx. 3.45 m long, 2.52 m wide, 2.52 m high.
- Nominal dimensions of the classic reference vehicle: length 3.40 m,
  width 2.52 m, height 2.52 m, wheelbase 1.80 m, track 1.90 m,
  radius 0.80 m.
- `wheel_FL`, `wheel_FR`, `wheel_RL`, `wheel_RR` are independent
  nodes sharing one mesh, with axle-centred origins. Their local X axis
  is outward; transform or spin about this axis as appropriate for the side.
- `door_front_lower`, `door_front_upper`, `door_rear` have independent
  hinge-centred origins, but there are no animations. Door gaps, clearances,
  seating and controls are approximate, not verified for animated entry.
- `chassis`, `cabin_shell`, `interior`, and `exterior_fittings` are static
  assemblies. Ground, cameras and lighting are preview-only and are not
  present in the GLB.
- 29,060 unique mesh triangles; 62,780 triangles when all wheel instances
  are counted. No required glTF extensions; embedded PNGs, metallic/roughness
  materials and alpha-blended glazing.

## Regeneration

From the GUI repository root, using Blender 4.3 or compatible:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb
```

For an editable Blender scene and optional studio renders:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb --blend /tmp/sherp.blend --preview /tmp/sherp-preview
```

The Python source is the editable procedural master; inspection/editing
of the GLB is also possible by importing it into Blender.

Reference for the vehicle's proportions (not distributed as an asset):
[SHERP Pro operator's manual, dimension drawings and characteristics](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Manual.pdf#page=22).
