# SHERP-inspired amphibious ATV asset

The binary glTF 2.0 model at `assets/vehicles/sherp.glb` is registered
as `:/vehicles/sherp.glb` in the GUI Qt resource collection. The asset
does not require Blender or third-party files at runtime. The separate AOWIS-GUI-Render repository provides vehicle rendering,
simulation and character collision proxies.

This original, unbranded geometric interpretation of the classic
short-wheelbase SHERP Pro is intended for real-time rendering, not
engineering manufacturing. The colour scheme, functional interior
layout and surface details are artistic choices. The geometry and ten small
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
  hinge-centred origins, but there are no animations. The lower front hatch has recessed tread geometry,
  rails and latches on its inner face; upper glazing has a separate pivot.
  Doors remain closed during driving; the asset has no door animation.
- `chassis`, `cabin_shell`, `interior`, and `exterior_fittings` are static
  assemblies. Ground, cameras and lighting are preview-only and are not
  present in the GLB.
- 42,890 unique mesh triangles; 76,610 triangles when all wheel instances
  are counted. No required glTF extensions; embedded PNGs, metallic/roughness
  materials and alpha-blended glazing.

## Cabin and physics alignment

The exterior silhouette, tyre geometry and wheel pivots are unchanged.
The raised rear bench platform sits behind the lowered front footwell, with
two separate belted seats, a narrow driver-only instrument console, pedals,
gear selector, slim steering levers, and an unobstructed central entry.
The front and side glazing are enlarged using thinner framing and a clear,
lightly tinted alpha-blended material. The entry treads move with the
lower hatch if its node is animated in the future.

The front seats and mounting rails sit 0.20 m farther forward than the
initial cabin layout; the hand controls are repositioned accordingly.
The front hatch has uninterrupted brushed-metal treads without raised
traction blocks.

The default cockpit eye is at glTF metres (-0.39, 1.93, 0.50), matched
to `mapGlobeVehicleCockpitCamera` in AOWIS-GUI-Render. The formed
mudguard profile remains unchanged and is approximated by Render's
character-only collider boxes; the render asset does not contain physics
objects. Dimensions and layout are original approximations of the
classic SHERP Pro, rather than a measured production cabin.

## Regeneration

From the GUI repository root, using Blender 4.3 or compatible:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb
```

For an editable Blender scene and optional studio and cockpit renders:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb --blend /tmp/sherp.blend --preview /tmp/sherp-preview
```

The Python source is the editable procedural master; inspection/editing
of the GLB is also possible by importing it into Blender.

Reference for the vehicle's proportions (not distributed as an asset):
[SHERP Pro operator's manual, dimension drawings and characteristics](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Manual.pdf#page=22).
