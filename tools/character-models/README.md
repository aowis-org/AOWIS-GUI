# The player's figure

`assets/characters/explorer.glb` (`:/characters/explorer.glb`) is the walking
player as seen by the camera behind him: an original explorer-scientist, built
completely by `generate_explorer.py`. No downloaded geometry, scans or logos.

- 80,000 triangles, about 1.84 m to the top of the hat, 19 joints, up to four
  weights per vertex. Metres, +Y up, +Z forwards.
- Clips `idle`, `walk`, `run`, `air`: loops on the spot, phase 0 of the gaits is
  the landing right heel. Legs are solved from foot paths that move with the
  ground, so the feet do not slide.
- The strides `WALK` and `RUN` in the generator must match `WalkStrideM` and
  `RunStrideM` in Render's `map_globe_character.h`. The test
  `aowis-map-explorer-asset` measures sliding and depth of the feet.

```bash
blender -b -P tools/character-models/generate_explorer.py -- --output assets/characters/explorer.glb [--render /tmp/explorer]
```
