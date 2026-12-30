# The player's figure

`assets/characters/explorer.glb` (`:/characters/explorer.glb`) is the player as
seen by the camera behind him, on foot and in the seats of all vehicles
(`map_globe_character_seat.cpp` in Render bends him into them). Man, photo textures and motion capture
come from the [Microsoft Rocketbox Avatar Library](https://github.com/microsoft/Microsoft-Rocketbox)
(MIT licence, (c) 2020 Microsoft). The licence text must stay with the figure:
`assets/characters/ROCKETBOX-LICENSE.txt`, also embedded in the application.
The bush hat is our own, in the cloth of his clothes.

`build_explorer.py` makes the GLB from a checkout of the library:

- avatar `Male_Adult_05`, 11,800 triangles, 1.86 m with hat, 52 joints (the
  bones of the face are merged into the head). Metres, +X right, +Y up, +Z forwards.
- clips `idle` (`m_idle_neutral_01`), `walk` (`m_walk_fast_02`) and `run`
  (`m_run_fast_01`): loops on the spot, phase 0 of the gaits is the landing right
  heel. The library has no jump; `air` is the flight phase of the run, eased
  towards standing.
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

The companion called with 0 is the figure of the second asset pack, or the explorer.

Written with Blender 4.0.
