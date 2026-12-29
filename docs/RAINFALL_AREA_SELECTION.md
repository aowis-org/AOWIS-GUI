# Rainfall areas and storms

Open Maps → Drainage Editor and create or pick a storm. The same persistent map viewport and camera are
used for all map modes. The left sidebar has the storm list and the drawing tools; the
Storm Inspector on the right has the properties of the picked storm. Select Rectangle or Free area on the left.

- Rectangle: right-drag between opposite geographic corners in either 2D
  or 3D. A 3D selection remains a WGS84 longitude/latitude rectangle rather
  than an arbitrary screen-space quadrilateral.
- Free area: the area is always closed, so there is no finishing step. Three
  right-clicks make a triangle. From then on the edge nearest to the pointer
  stretches to it as a preview, and a right-click puts a new corner there. The
  preview is red where the area would cross itself; such a click is refused.
- Moving corners works at any time, also without a tool and during or after a
  calculation: over a corner the pointer turns into four arrows, and a left or right
  drag moves that corner. A rectangle follows as a whole and its opposite corner
  stays put, unless Free area is active. An invalid shape is drawn red and snaps
  back on release.
- Backspace undoes the last step since a tool was started or stopped. Escape gives up a
  drag in progress, otherwise it stops the tool; so does clicking the tool's
  button again. Stopping keeps the area. A tool started again continues with
  the existing area, also Free area on a rectangle. Clear area removes it.
- Starting a calculation does not stop the tool.
- Left/middle navigation and modifier-based globe navigation keep their existing
  behaviour. Walking/vehicle mode is unavailable while in the Drainage Editor.

The selected area is stored as WGS84 longitude/latitude vertices, independent
of display mode and camera. The existing native 2D and globe overlay callbacks
draw the outline and markers. Switching away from Drainage Editor hides the
overlay and stops the tool; the completed area is saved with its storm. A missed globe pick cannot commit an invented location. Invalid
self-intersecting or zero-area polygons and unsupported antimeridian selections
are rejected. The area can have any size; the server decides what it can calculate, see Storms.

## Rainfall parameters

A new storm starts with illustrative defaults: uniform rainfall of
20 mm/h for 60 minutes (20 mm total) and 100% effective runoff.

- Rainfall intensity (mm/h) and duration (whole minutes) produce a live gross
  event-depth preview. The server stores `depth_mm = intensity * duration_seconds / 3600`
  and `duration_seconds`, not intensity in place of depth.
- Effective runoff fraction is displayed as a percentage and converted to
  [0,1]. It is not a calibrated infiltration model.

They are fields of the Storm Inspector (`RainfallParametersPanel`).
`parameters()` keeps the exact values, also where a field shows fewer digits, so
showing a storm never changes it. `rainChanged()` and `runoffChanged()` report
edits by the user only. The pure C++ validation checks the inputs against the
server's bounds.

## Storms

A storm is a named rainfall area with its rainfall parameters and its calculated
result. Storms are saved in the Hydrology server, not in the network project, so
every GUI connected to that server sees the same list. The API is described in
`docs/SAVED_STORMS.md` of AOWIS-SERVER-HYDROLOGY. A server without saved storms
is detected by its `/status` and named in the sidebar.

- Drainage Editor creates, duplicates and deletes storms and draws their area on
  the left; name, rain, cell size and calculation are in the Storm Inspector. Every edit is saved by itself shortly after it was made; a drag is
  saved when it ends. The slider Show result on map puts the result behind the drawing;
  at 0 it is hidden. Editor and Monitor each have their own opacity.
- Background map, at the top of both sidebars, fades the map so that the rest stands out.
  Each mode has its own, independent of the Distribution modes; far left shows the map as it is.
- In both modes, everything about storms is in one collapsible group of the left sidebar.
  Other parts of the drainage model (SWMM) get groups of their own below it.
- The Editor draws all storms as thin outlines. Without a tool, a click on an
  outline picks that storm. A drag that starts there still moves the map, and
  corners of the picked storm come first.
- Drainage Monitor offers the calculated storms and shows the result with
  heatmap opacity, rivers with flow direction, grid and D8 directions. It changes nothing. A right-click on the map
  sets the marker and shows the values of that cell in the inspector; Escape or a right-click beside the
  result ends that. Left clicks only pan and focus the map. The inspector says so, and until the first
  marker is set also a hint on the map (`drainage_marker_hint.h`).
- Zoomed out, nobody hits a river that is one cell wide. A right-click therefore takes the
  strongest stream within 8 pixels (at least 0.1 km² drains to it), and the inspector
  says how far away it is. Zoomed in until a cell is that large, and while standing water
  or generated runoff is shown, the clicked cell itself is taken.
- Show drainage basin, below the values of a cell, outlines everything that drains to it.
  The basin stays while other cells are inspected and ends with Escape or another storm. The
  slider below it sets tint and border width; far left it snaps to hidden and keeps the basin.
  In 3D the tint is part of the heatmap's tiles, so that it follows the terrain. The inspector warns when the basin reaches the edge of the
  calculated terrain, because it may then continue beyond it. Very long outlines are
  simplified by a few cells for drawing; the area counts every cell.
- The Storm Inspector is the same in both modes, read-only in the Monitor. There it
  names the settings the shown result was calculated with, also after the storm was edited.
  It can be closed like the Entity Inspector; picking a storm or a cell opens it again.
- The picked storm is shared by both modes. Picking a storm out of view moves the
  map to it.

The coloured dot in the list and the text in the inspector show the state:

| State | Meaning |
| --- | --- |
| Not calculated | There is no result yet |
| Calculating | The server works on it; the previous result stays visible |
| Ready | The result belongs to the shown area and rainfall |
| Outdated | The storm was edited since; a dashed outline shows the calculated area where it differs |
| Failed | The reason is shown; the previous result stays |

The server runs the whole calculation (terrain, rainfall, redistribution,
inundation). The GUI only starts, follows and aborts it, so a calculation goes
on while the mode is switched or the GUI is closed. A storm can be edited while it
is calculated; the result then belongs to the values it was started with.

A storm whose result has no depth raster (unresolved partial merge) must never
be treated as zero depth. Conditional pond allocation is reported. Rain falls only
in the exact closed polygon, and the terrain around it is limited, so water can
leave it. This is a static terrain screening model, not a flood forecast or
time-dependent flow simulation.

### Code

`src/drainage/`, all created by `MapWorkspaceWidget`:

- `StormStore`: the list, the picked storm and edits on their way to the server.
  Requests go out one after another, so an edit is always saved before the
  calculation that needs it.
- `StormResultView`: the picked storm's result on the map, shared by both modes.
- `DrainageBasin`: asks the server for the outline of a basin (`catchment-tasks`, needs
  `catchment_outlines` in the server's `/status`), follows and aborts that.
- `DrainageBasinFill` and `drainage_style.h`: the tint of a basin, and what the sliders mean.
- `StormFlowPreparation`: has the server calculate water volume and flow speed when they
  are first wanted (`flow`, needs `storm_flow` in `/status`).
- `StormWaterways` and `RainfallWaterwayOverlay`: read the waterways for the visible part
  of the map (`waterways` in `/status`) and draw their arrows.
- `DrainageOverlayCache`: the finished drawing of the 2D map. It is made 20 % of the map's
  longer side larger on each side while panning and then only moved. Whatever changes what
  `MapMonitorContainer::drawDrainageMap()` draws has to call `redrawDrainage()`.
- `RainfallWaterwayArrows`: where these arrows are. Chosen on a grid fixed to the map, once
  per zoom step, so that they do not change while panning. The D8 directions likewise
  sample cells whose column and row are multiples of a power of two.
- `rainfall_reliability.h`: what every quantity is worth, in words. All texts about that
  come from there.
- `StormEditorPanel` and `StormMonitorPanel`: the two left sidebars.
- `StormInspector` in its `StormInspectorDock`: the right sidebar of both modes. The main
  window places the dock and hides the Entity Inspector meanwhile.

Regression tests: `aowis-storms` and `aowis-storm-panels`.

## Flow direction, water volume and flow speed

- Rivers and flow direction draws the waterways with arrows. The slider sets the width of the
  lines; far left it snaps to off, which also hides the arrows. The arrows hardly change their size. Zoomed out these are the large
  rivers, zoomed in also brooks; about one stream per 60 pixels. Larger arrows mean more
  upstream land. River detail shifts that limit by up to 16 times the upstream land to either
  side (`StormWaterways::wantedArea()`). Rivers keep their width; streams below the usual
  limit get thinner lines and no arrows. The sidebar names the limit that was really used:
  the server raises it when too many cells are in view, `StormWaterways::limitPoints()` when
  the additional lines were too many to draw (the globe takes fewer than the 2D map), and below 0.05 km² or 30 cells the terrain data shows no
  real streams. The lines are drawn over every heatmap. The D8
  directions of single cells are independent of this.
- Below the river sliders the sidebar says whether the rivers for the shown part of the map are
  up to date, awaited from the server, arriving (with a percentage and a bar), or failed. Waits
  below 0.4 s show nothing, so that short pans do not flash (`StormMonitorPanel::refreshRiverProgress()`).
- `StormWaterways` remembers the last 12 views it has read (at most 1.5 million points, 36 MB),
  also those of other storms on the same or another terrain. Going back to one of them, or
  moving River detail back, shows the rivers at once without asking the server. A changed
  connection forgets them.
- The server reads rivers from an index of the terrain (`waterway_index` in its `/status`).
  Terrains calculated before it had one get theirs when their rivers are first wanted; the
  sidebar shows how far that is. If it fails, the server searches the terrain as before.
- Storm water volume is the runoff of the whole storm that passes a cell (m³). Flow speed is
  an estimate for streams (m/s). The server calculates both when one of them is chosen or
  a cell is clicked; the drop-down shows "Calculating…" meanwhile. How they are calculated is
  in `docs/STORM_FLOW.md` of AOWIS-SERVER-HYDROLOGY.
- With an older server the drop-down does not offer them and the slider is disabled.

### How reliable the values are

The drop-down, the tooltip of the colour ramp and the inspector ("How reliable is this?") name one of three levels:

| Level | Quantities | What to expect |
| --- | --- | --- |
| From terrain data | Contributing area, flow direction, elevations | Good for valleys and rivers, weak on flat land and in towns; culverts, ditches and sewers are not known |
| Simplified model | Storm water volume, standing-water depth, generated runoff | The volume is an upper limit; shallow depths are uncertain because heights can be off by a metre or more; runoff is as good as the entered values |
| Rough estimate | Flow speed | Width, depth and roughness are assumed; a factor of two up or down is normal |

A cell shows the speed as a range, "about 1.2 m/s, likely between 0.6 and 2.5". 0 means no
estimate, not standing water.

## Large areas

- Cell size averages the terrain over blocks of the native grid (`grid_coarsening` of
  the storm), for areas that would take too long or do not fit into the server's memory.
- Above Calculate, the inspector shows what the server expects: time, cells, memory and
  disk space. The estimate is read again when the area or the cell size changes. What
  does not fit cannot be started; the text names a cell size that would. Older servers
  have no estimate, and the storm can be calculated without it.
- A storm that needs more memory than the server has free can be calculated in chunks, if
  the server offers it (`chunks` in the estimate). Calculate then asks first and says why,
  how long it takes, how much disk space it needs and from which cell size it would fit.
  The consent goes along with the request. If the memory has only become too small since
  the estimate, the server refuses without it and the question comes then.
- A running calculation shows its percentage and the remaining time. Abort stops it.
- A result with more than 25 million cells is downloaded in blocks (`stride`). The map
  then shows the maximum of each block, and for flow directions the link of its middle
  cell. Inspecting a cell always reads the full grid.
- Zoomed in on such a result, `RainfallDepthDetail` reads the visible part again in
  finer blocks, down to single cells, with half a map beyond each edge. It reads the next
  part when less than a fifth of a map is left there, so a slow pan never reaches the edge.
  The overview is drawn around it: a fast pan or zoom shows coarser blocks until the server
  has answered, never a gap. Both use the colour scale of the whole result. Reading a part
  gives way to clicks on cells and to another quantity.

## Standing-water depth visualization (2D)

For a calculated storm the GUI uses the same Hydrology connection to retrieve the float32 little-endian depth raster in sequential
512×512 (or smaller edge) windows. This is asynchronous HTTP delivery; the
full raster and its max-depth overview are held in memory. New native terrain
jobs keep original sample elevations and report sample-centred control-volume
raster geometry. The engineering display constructs native terrain quads
between the sample positions and uses the maximum of each quad's four corner
results. This is a conservative visualization, not the wet area or physical
volume of the quad; inspection and D8 links use the actual sample locations
and original server values. Older quad-based results are drawn unchanged. Invalid
geometry, nonfinite/negative samples, incomplete transfers and incorrect
byte counts fail the download rather than being displayed as dry cells.
A failed download can be retried without calculating again. A new result
replaces the old display, and leaving the drainage modes hides it.

The engineering layer draws original DEM mesh quads in the shared bgfx
2D map overlay and globe raster overlay. At overview zoom it draws the
maximum of each coarse block. The map legend identifies the corner maximum
display. The engineering grid uses the same quad geometry.
The visible draw list is bounded independently of solver resource limits: the 2D map
draws the finest level with at most `MaximumDrawnCells` (64,000) blocks in view, which
on a 1600 × 1000 map are 5 to 10 pixels large, and individual cells further in. Up to
`MaximumInterpolatedCells` (16,000) of these are interpolated between the DEM nodes. The
globe has no such levels, its tiles have the maximum of every texel.
The downloaded result determines a fixed 0-to-global-maximum scale in metres,
so panning/zooming never changes its color meaning. Dry cells are transparent.
A zero-depth result is explicitly labeled as no standing water.

### HUD legend

While a result is shown, the map has the same HUD legend as the Distribution
Monitor (`MapBgfxHud`, bottom right, also in fullscreen):

- The Heatmap drop-down selects contributing area (the default), storm water volume,
  flow speed, standing-water depth, generated runoff or None. None hides the heatmap and keeps the raster, so
  switching it back on needs no download. Depth is not offered when the model
  outcome has no depth raster; runoff is shown instead. Download progress and
  failure appear in the drop-down, and choosing the quantity again retries.
- Clicking the colour ramp opens the palette menu with Flip and Reset. The
  choice is saved as `rainfall_palette` / `rainfall_palette_flipped`,
  independently of the monitor's heatmap palette.
- For depths on native DEM nodes, the Depth display drop-down selects
  Engineering or Smooth (visual only).

Values stay in SI units. The Drainage Monitor sidebar has opacity, flow direction, grid and D8 directions,
the inspector the values of a clicked cell. `Rainfall::legendContent()` builds the legend from
`StormResultView::legendState()`; the overlay, globe tiles and legend
all use one `Rainfall::HeatmapStyle`.

Globe heatmaps reuse the terrain-draped tile overlay so they
follow the retained terrain. Render makes these tiles on worker threads:
`StormResultView::heatmapTiles()` therefore hands out the present raster and
style, which never change, instead of reading the view later. Rivers and arrows
out of sight are left out before they need a terrain height
(`RainfallWaterwaySight`). Time-dependent playback remains
unavailable with this static solver. Large results need RAM for the source
grid and maximum-depth overview, limited to 25 million cells.
