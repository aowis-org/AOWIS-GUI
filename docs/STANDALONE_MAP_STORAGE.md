# Folders for terrain and map tiles (Standalone)

Settings, Map Settings, "Storage" has one folder for terrain and one for map
tiles. The normal GUI does not have this group: there the map server decides.

- **Change folder** puts the files into the subfolder `aowis-terrain` or
  `aowis-map-tiles` of the chosen folder, so both can share a drive. It asks
  whether to move the existing files (the default) or to start empty. The old
  files then stay where they are.
- **Moving** goes on in the background and can be aborted. The original files are
  deleted only after all copies were compared. The map stays usable.
- **Limit** (map tiles only, none by default): above it, the tiles that were not
  used for the longest time are deleted until 85 % of it are left. The check runs
  about every 30 seconds.
- **Clear** deletes everything of one kind. Terrain is never deleted
  automatically.
- **Missing drive**: noticed within a few seconds, and so is its return. Map tiles
  are loaded without being saved. There is no terrain, and the calculation of a
  storm fails with a request to connect the drive; nothing is downloaded to
  another place.

## How it works

`StandaloneMapStorage` (`src/services/`) owns the two `CacheLocation`s of the
embedded MAP library that all readers share. MAP's `docs/cache-storage.md`
describes how files are moved.

A chosen folder has the file `aowis-map-storage.json` with an id. The folder counts
as available only if the id is the remembered one: without its drive, an empty
folder can be left in the same place.

The GUI preferences, group `standalone_map_storage`, have the folder of each kind
(none for the default one), the limit, and what an interrupted move left to do:
`*_copying` is a folder with incomplete copies, `*_left` are folders whose files
are not all deleted yet. The next start takes care of both in the background.

Default folders: `maptiles` and `terrain` in the application's data folder, on
Windows terrain is in its cache folder. `maptiles/provider-catalogs` belongs to the
provider settings and always stays there.
