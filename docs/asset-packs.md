# Asset packs

Large assets that are not part of the application do not belong into this repository. Put them as ZIP
files into the folder `assets` of the configuration directory:

| System | Folder |
|---|---|
| Linux | `~/.config/aowis/gui/assets/` (`$XDG_CONFIG_HOME` if set) |
| Windows | `%LOCALAPPDATA%\aowis\gui\assets\` |
| macOS | `~/Library/Preferences/aowis/gui/assets/` |

The packs are read where they are; nothing is unpacked. Only small pictures of the figures are kept, see below. The browser build has no
such folder.

**Walking figure:** the first pack by file name that contains a `.glb` with a
skeleton and animations replaces the built-in explorer in the third-person
camera (C while walking). A right click on a person in the walking menu (Tab) sets another one or the
explorer as the player character, also for the next start.
All figures of all packs can also be placed as other people: they are in the walking menu (Tab) under the name
of their pack, beside the explorer, with a picture drawn from the model. It is drawn once and kept as
`cache/<name of the figure>.png` in the same folder until the pack changes; the folder `cache` may be deleted at any time. The file name inside the archive does not matter. The
requirements for the model, including simulated clothing, are in "The player's
figure" of Render's `docs/host-integration.md`. If the figure cannot be used,
the log says why and the explorer walks. The folder is read once per map view, so
restart the GUI after changing it.

**What a figure's animations are for:** a text file with the name of the model and the ending `.json` beside it in
the archive (`figure.json` for `figure.glb`) lists resting poses and gestures for somebody who stands still, how
often they come, and after how many seconds the player's own figure begins. With `"animations": { "menu": true }` the
animations can also be chosen in the walking menus; without it they are not offered. "The player's figure" of Render's
`docs/host-integration.md` describes the format. It can be changed in the archive without touching the model; what
it gets wrong is left out with a line in the log. Without it the figure stands as before.

Code: `src/config/asset_packs.cpp` and `figure_pictures.cpp`, test `aowis-asset-packs`.
