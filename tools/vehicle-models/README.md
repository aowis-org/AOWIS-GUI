# SHERP-inspired amphibious ATV asset

The binary glTF 2.0 model at `assets/vehicles/sherp.glb` is registered
as `:/vehicles/sherp.glb` in the GUI Qt resource collection. The asset
does not require Blender or third-party files at runtime. The separate AOWIS-GUI-Render repository provides vehicle rendering,
simulation and character collision proxies.

This original, unbranded geometric interpretation of the classic
short-wheelbase SHERP Pro is intended for real-time rendering, not
engineering manufacturing. The colour scheme and surface details are artistic choices. The cabin
layout follows published factory drawings; its dimensions are fitted
to this original model and are not factory measurements. The geometry and the small
embedded colour ramps were built procedurally; no external meshes,
artwork, photographs, logos or texture files are incorporated.

## Coordinate system and structure

- Metres, glTF right-handed convention: +Y up, +Z forward, +X vehicle right.
- Root `sherp`: origin at ground level midway between the two axles.
- Actual exported maximum bounds, including guards and accessories:
  approx. 3.45 m long, 2.52 m wide, 2.52 m high (closed).
- Nominal dimensions of the classic reference vehicle: length 3.40 m,
  width 2.52 m, height 2.52 m, wheelbase 1.80 m, track 1.90 m,
  radius 0.80 m.
- `wheel_FL`, `wheel_FR`, `wheel_RL`, `wheel_RR` are independent
  nodes with axle-centred origins and no rotation of their own; the
  wheel's parts are their children.
- The independently hinged front and rear upper and lower doors each
  include nested folding ladder sections and two pairs of strut parts.
  The rear additionally has two pairs of support cable segments.
  The exported GLB is in the closed, stowed driving pose; it contains
  no animation tracks.
- `chassis`, `cabin_shell`, `interior`, `exterior_fittings` and
  `exterior_equipment` are static
  assemblies. Ground, cameras, lighting and the optional ergonomic reference are
  preview-only and are not present in the GLB.
- 315,521 triangles. No required glTF extensions; embedded PNGs,
  metallic/roughness materials and alpha-blended glazing.

## Surface and equipment

`generate_sherp.py` builds and checks hull, cabin, entrances and controls.
As its last step it calls `sherp_exterior.py`, which adds the tyres with
their beadlock rims, lamps, mirrors, intake, exhaust, winch, solar panel,
traction boards, cases and other expedition equipment, sets all colours
(`PALETTE`) and bakes contact shading and dust with `vehicle_kit.py`.
It does not touch hinges, openings or the overall size; the test
`aowis-map-sherp-asset` guards those. The equipment has no collision
boxes of its own.

## Cabin and physics alignment

The tyres, outer mudguards and
wheel pivots are unchanged. The revised front fittings reduce the
closed overall length by about 12 mm; width and height are unchanged. Each rear side wall now has two real
glazed apertures with rubber frames and matching interior lining. The cabin was remodelled using the
classic SHERP Pro operator's manual, pp. 20–21, and parts catalogue,
pp. 17 (front door), 25 (seats and shelves), 38 (interior panels) and
52 (control arms).

- Two adjacent bent steering arms at the driver's left sill, with
  short transverse rubber handles; clutch and accelerator in the
  driver's footwell.
- Four overhead gauges in a shallow, flush-mounted front headliner
  pod. Its tapered top follows the roof slope and the face is tilted
  12 degrees down; no hanging brackets or lowered instrument panel.
  The row is visible from the original driver's eye when looking up,
  while the normal forward view remains clear. The separate tyre
  pressure gauge remains by the left windscreen pillar.
- Two low-mounted padded front seats, with their rails, belt fittings
  and centre console moved 0.12 m forward and 0.10 m down from the
  previous cabin. The revised short pedestals meet the floor without
  penetrating it; steering grips are moved down and forward. The
  footwell, pedals and switch console keep their existing positions. The narrow centre
  panel carries the gearbox selector, parking brake and other controls.
- Flat brushed-metal inner front hatch with perimeter seals, a recessed
  handle, latch hardware and a compact two-section folding ladder.
- A rear floor slightly above the front one (1.11 m above ground, versus
  1.055 m), two facing benches (1.375 m) on which three people each sit
  upright under the roof, and a central engine enclosure
  with service cover at 1.594 m above ground. The narrower front backrests and compact driver-side control pod
  leave the central route clear for crouched boarding. Two large rear passenger
  panes per side have actual apertures in both shell and lining,
  with solid headers, sills, pillars, gaskets and thin clear glazing.
  The rear grab rail and ventilation slots sit below the glass.

The default cockpit eye is at glTF metres (-0.36, 1.87, 0.98), matched
to the shared boarding and driving anchor in AOWIS-GUI-Render. Compared
with the preceding cabin, the eye moves 0.27 m forward and 0.16 m down.
The seat cushion is approximately 0.40 m wide and 0.45 m deep, its top
1.24 m above the model ground and 0.185 m above the footwell. The eye
is 0.63 m above the cushion. A simplified seated adult reference defines the eye, hip,
knee, ankle, shoulder, hand and foot positions used during modeling.
The generator checks reference segment lengths, knee and roof
clearance, 9 actual closed-windscreen sightlines from the driver's eye,
the headliner mounting geometry, projected perimeter of all four overhead
gauges when looking up, and 20 actual instrument-face sightlines, and 24 rear-window sightlines. These are geometric
fit estimates, not measured production specifications or formal
ergonomic certification. The physics collision proxy types and tyre and
mudguard geometry are unchanged; closed bounds are derived from the GLB; the GLB does not contain physics
objects or any part of the mannequin.

## Front entrance rig

The entrance is inspired by the classic SHERP entry sequence (operator's
manual, p. 38): raise the windscreen, then lower the front hatch. A
two-section folding ladder is an adaptation for this virtual vehicle.
The headlights, grab handles, sill and hinge anchors stay on the
stationary cabin. The closed hatch aperture is 0.71 m wide and both
ladder treads are continuous metal surfaces, approximately 0.38 m and
0.68 m above ground in the deployed pose.

All hinge rotations are about the local glTF X axis, measured from
the closed/stowed rest transform. The opening sequence is:

| Node | Parent | Open rotation |
| --- | --- | ---: |
| `door_front_upper` | `sherp` | -88° |
| `door_front_lower` | `sherp` | +145° |
| `door_front_ladder` | `door_front_lower` | +215° |
| `door_front_ladder_extension` | `door_front_ladder` | +180° |

Interpolate the signed ladder angle through +215°, not the equivalent
-145° shortest quaternion path, so the ladder unfolds along the
outside of the lowered hatch. Reverse the sequence to close.

For each side, `door_front_strut_left_body` /
`door_front_strut_left_rod` and their right-side counterparts are
root-relative nodes. The body origin is the fixed ball-stud anchor;
the rod origin is the moving ball-stud anchor. Transform the rod's
rest position by the upper window hinge rotation about its pivot,
then orient both meshes with the rotation from the rest anchor-to-anchor
direction to the current anchor-to-anchor direction (no scaling).
The cylinder is 0.265 m long and the rod 0.305 m.

The generator validates the deployed rung heights, opening width,
strut extension and twelve front-entrance sightlines. These are
geometry checks, not a full moving collision qualification. The accompanying
Render entrance mechanism now supports previewing
the complete moving rig: approach a stopped SHERP in walking mode,
open the Tab vehicle menu, and press 2. Repeat to close or reverse.
Enter from the front of a stopped SHERP starts scripted first-person
boarding: align, unfold, climb, duck, turn to the driver’s seat, and close.
Enter cancels while boarding. Side entry remains immediate. Enter in
the driver's seat opens the front entrance and exits through it, looking
toward the hatch while it opens. Render owns the timeline and handoff.

## Rear entrance rig

The classic Pro parts catalogue lists separate rear window hinges and
lift stays, and steel support cables for the lower rear door. The
operator's manual describes passage over the engine compartment.
The virtual rear hatch follows that split layout; the fitted dimensions
and folding ladder are original adaptations, not factory measurements.

| Node | Parent | Open local glTF X rotation |
| --- | --- | ---: |
| `door_rear_upper` | `sherp` | +88° |
| `door_rear_lower` | `sherp` | -90° |
| `door_rear_ladder` | `door_rear_lower` | +100° |
| `door_rear_ladder_extension` | `door_rear_ladder` | -180° |

The window lifts overhead on two telescoping stays. The lower gate
folds out to form a loading platform supported by two steel cables.
Each cable is represented by fixed-length segments which unfold and
become taut; the nested ladder deploys from the lower gate, with treads
approximately 0.425 m and 0.860 m above ground. Close in reverse order.
The exported model remains closed and all hinges are pivot-centred.

Enter behind a stopped SHERP starts scripted rear boarding:
align outside the platform sweep, open, climb, duck under the window,
step down to the rear floor and over the engine cover, then turn
into the driver's seat while the rear entrance closes behind the player.
The cockpit eye remains unchanged. The generator checks the deployed
rungs, rear aperture and overhead passage through the cabin. Full-body
actor animation and moving entrance collision remain separate work.

## Regeneration

From the GUI repository root, using Blender 4.3 or compatible:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb
```

Add `--card /tmp/card.png` for the picture in the vehicle menu; scale it to
480 × 400 and save it as `assets/vehicles/sherp-preview.png`.

For an editable Blender scene, a separate scene containing the seated
fit reference, and optional studio, cockpit, rear-passenger and
cutaway ergonomic renders:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb --blend /tmp/sherp.blend --fit-blend /tmp/sherp-fit.blend --preview /tmp/sherp-preview
```

For a separate fully opened Blender scene and closed/open/front/side
studio views of the entrance:

```bash
blender -b --python tools/vehicle-models/generate_sherp.py -- --output assets/vehicles/sherp.glb --entry-blend /tmp/sherp-entry-open.blend --entry-preview /tmp/sherp-entry-preview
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


- [SHERP Pro parts catalogue, rear door and rear window](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Parts-Catalog_a5-eng_original.pdf#page=24).
- [SHERP Pro operator's manual, boarding through the engine compartment](https://sherpatvsales.com/wp-content/uploads/2021/08/Sherp-Pro-Manual.pdf#page=50).
