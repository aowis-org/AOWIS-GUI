# SHERP-inspired amphibious ATV asset

The binary glTF 2.0 model at `assets/vehicles/sherp.glb` is registered
as `:/vehicles/sherp.glb` in the GUI Qt resource collection. The asset
does not require Blender or third-party files at runtime. The separate AOWIS-GUI-Render repository provides vehicle rendering,
simulation and character collision proxies.

This original, unbranded geometric interpretation of the classic
short-wheelbase SHERP Pro is intended for real-time rendering, not
engineering manufacturing. The colour scheme and surface details are artistic choices. The cabin
layout follows published factory drawings; its dimensions are fitted
to this original model and are not factory measurements. The geometry and ten small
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
  hinge-centred origins, but there are no animations. The lower front hatch has a plain metal liner, shallow
  boarding channels, seals and latches on its inner face; upper glazing has a separate pivot.
  Doors remain closed during driving; the asset has no door animation.
- `chassis`, `cabin_shell`, `interior`, and `exterior_fittings` are static
  assemblies. Ground, cameras and lighting are preview-only and are not
  present in the GLB.
- 45,962 unique mesh triangles; 79,682 triangles when all wheel instances
  are counted. No required glTF extensions; embedded PNGs, metallic/roughness
  materials and alpha-blended glazing.

## Cabin and physics alignment

The exterior silhouette, tyre geometry, outer mudguards, door hinges
and wheel pivots are unchanged. The cabin was remodelled using the
classic SHERP Pro operator's manual, pp. 20–21, and parts catalogue,
pp. 17 (front door), 25 (seats and shelves), 38 (interior panels) and
52 (control arms).

- Two adjacent bent steering arms at the driver's left sill, with
  short transverse rubber handles; clutch and accelerator in the
  driver's footwell.
- Four overhead gauges and a small tyre pressure gauge by the left
  windscreen pillar. A low driver-only switch panel leaves the main
  glazing unobstructed.
- Two low, forward padded seats with integrated reclined backrests,
  rails and small belt fittings. The narrow centre panel carries the
  gearbox selector, parking brake, ignition and other small controls.
- Plain metal inner front hatch with two shallow channels and
  perimeter seals; no ladder-like array of protruding blocks.
- A lowered rear aisle, paired storage benches and a compact service
  cover behind the front seats. Interior lining and sill caps close
  the gaps between inner hull and cabin walls.

The default cockpit eye is at glTF metres (-0.36, 1.98, 0.46), matched
to `mapGlobeVehicleCockpitCamera` in AOWIS-GUI-Render. The seat cushion
is approximately 0.45 m wide and 0.45 m deep, its top 1.29 m above the
model ground and 0.235 m above the footwell. The eye is 0.69 m above
the cushion; the sloped roof has clearance above the eye. These are
model-space design estimates, not measured production specifications.
The physics collision proxies and tyre and mudguard geometry are
unchanged; the GLB does not contain physics objects.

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

Factory references (used as layout references only; drawings and
graphics are not redistributed in the asset):

- [SHERP Pro operator's manual, overall dimensions](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Manual.pdf#page=22)
- [SHERP Pro operator's manual, cockpit layout](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Manual.pdf#page=25)
- [SHERP Pro parts catalogue, seats and shelves](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Parts-Catalog_a5-eng_original.pdf#page=27)
- [SHERP Pro parts catalogue, steering controls](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Parts-Catalog_a5-eng_original.pdf#page=54)
- [SHERP Pro parts catalogue, front door](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Parts-Catalog_a5-eng_original.pdf#page=19).

