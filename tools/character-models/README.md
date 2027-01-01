# The player's figure

`assets/characters/explorer.glb` (`:/characters/explorer.glb`) is the player as
seen by the camera behind him, on foot and in the seats of all vehicles
(`map_globe_character_seat.cpp` in Render bends him into them). Man, photo textures and motion capture
come from the [Microsoft Rocketbox Avatar Library](https://github.com/microsoft/Microsoft-Rocketbox)
(MIT licence, (c) 2020 Microsoft). The licence text must stay with the figure:
`assets/characters/ROCKETBOX-LICENSE.txt`, also embedded in the application.
The bush hat is our own, in the cloth of his clothes.

`build_explorer.py` makes the GLB from a checkout of the library:

- avatar `Male_Adult_05`, 1.86 m with hat, 52 joints and 15 for the face. Metres, +X right, +Y up, +Z forwards.
- clips `idle` (`m_idle_neutral_01`), `walk` (`m_walk_fast_02`) and `run`
  (`m_run_fast_01`): loops on the spot, phase 0 of the gaits is the landing right
  heel. The library has no jump; `air`, for falling, is the flight phase of the run,
  eased towards standing.
- clips `crawl` (hands and knees) and `prone` (flat on the ground), added afterwards by
  `add_crawl_clips.py`, which also takes other figures with these joint names.
- colour 2048, relief and roughness 1024 pixels. Roughness comes from the
  specular photos, the share of skin (alpha) from colour and position.
- The strides it prints must match `WalkStrideM` and `RunStrideM` in Render's
  `map_globe_character.h`; the test `aowis-map-explorer-asset` measures sliding.

```bash
git clone --filter=blob:none --sparse https://github.com/microsoft/Microsoft-Rocketbox
cd Microsoft-Rocketbox && git sparse-checkout set --no-cone \
    'Assets/Avatars/Adults/Male_Adult_05/' 'm_walk_fast_02.max.fbx' 'm_run_fast_01.max.fbx' 'm_idle_neutral_01.max.fbx'
blender -b -P tools/character-models/build_explorer.py -- --rocketbox <checkout> --output assets/characters/explorer.glb
```

```bash
python3 tools/character-models/add_crawl_clips.py --cmu 133_01.bvh --mesh2motion crawl-rm.glb \
    explorer.glb assets/characters/explorer.glb
```

The crawl on hands and knees is recording 133_01 of the
[CMU Graphics Lab Motion Capture Database](http://mocap.cs.cmu.edu) (free for all uses),
BVH version by B. Hahne. The other one is `Crawl RM` of
[Mesh2Motion](https://github.com/Mesh2Motion/mesh2motion-app) (CC0 1.0), its GLB without
meshopt compression. The script fits both to the figure's own limbs, plants hands, knees
and feet, and spaces the poses evenly along the way covered.

`add_jump_clips.py` adds the jumps: `jump` on the spot is recording 13_41 of the same database, `leap` out of a
run is 127_21, and `leap_mirrored` is its mirror image, for taking off with the other foot. The two
numbers are the seconds at which the feet leave the ground and touch it again. The height of the flight is taken
out, since Render moves the figure up and down, and a lean of the hips that comes from the markers.
Render uses `air` only for falling deep.

```bash
python3 tools/character-models/add_jump_clips.py --stand 13_41.bvh 1.48 2.06 --run 127_21.bvh 0.63 1.09 \
    --run-upright 0.4 explorer.glb assets/characters/explorer.glb
```

The face is added last, by `add_face.py`: joints for eyes, lids, brows, jaw and mouth from the
facial bones of the avatar, which `build_explorer.py` merges into the head, and new eyeballs
with cornea and painted iris. Render's `map_globe_character_face.h` moves them.

```bash
blender -b -P tools/character-models/face_shares.py -- Male_Adult_05.fbx shares.npz
python3 tools/character-models/add_face.py --shares shares.npz explorer.glb assets/characters/explorer.glb
```

How thin the skin is, so that ears and fingers glow against the sun, is measured at the very end:

```bash
pip install numpy pillow scipy embreex
python3 tools/character-models/bake_thinness.py explorer.glb assets/characters/explorer.glb
```

`assets/characters/explorer-preview.png` is the picture in the walking menu, 480 x 640, drawn by Render's
`mapGlobeFigurePreview()`. Draw it again when the figure changes.

The companions called with 0 look like the player.

Written with Blender 4.0.
