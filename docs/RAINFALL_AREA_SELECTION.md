# Rainfall area selection

Open Maps → Drainage Editor. The same persistent map viewport and camera are
used for all map modes. Select Rectangle or Free area in the rainfall sidebar.

- Rectangle: right-drag between opposite geographic corners in either 2D
  or 3D. A 3D selection remains a WGS84 longitude/latitude rectangle rather
  than an arbitrary screen-space quadrilateral.
- Free area: right-click to place polygon vertices. Finish polygon (or Enter)
  closes the polygon. Backspace or Undo vertex removes the last point.
- Escape or Cancel selection abandons the current draft and restores the
  previous completed area. Clear area removes all selection geometry.
- Left/middle navigation and modifier-based globe navigation keep their existing
  behaviour. Walking/vehicle mode is unavailable while in the Drainage Editor.

The selected area is stored as WGS84 longitude/latitude vertices, independent
of display mode and camera. The existing native 2D and globe overlay callbacks
draw the outline and markers. Switching away from Drainage Editor hides the
overlay and cancels an unfinished draft; the completed area is retained for the
session. A missed globe pick cannot commit an invented location. Invalid
self-intersecting or zero-area polygons and unsupported antimeridian selections
are rejected. No simulation size limit or cell estimate is introduced.

## Rainfall parameters

The sidebar also provides editable event and simulation inputs. Defaults are
illustrative: uniform rainfall of 20 mm/h for 60 minutes (20 mm total),
100% effective runoff, 120 minutes of total simulation time and 30 m terrain
grid spacing. They are retained in the editor during mode switches, not saved
to the network revision. Clearing or redrawing the area leaves them intact.

- Rainfall intensity (mm/h) and duration (whole minutes) produce a live gross
  event-depth preview. The scenario API receives `depth_mm = intensity * duration_seconds / 3600`
  and `duration_seconds`, not intensity in place of depth.
- Effective runoff fraction is displayed as a percentage and converted to
  [0,1] for the scenario API. It is not a calibrated infiltration model.
- Simulation duration is elapsed time from the start of rainfall, including
  any time after rain stops. It must not be shorter than the rainfall duration.
  It is reserved for time-dependent routing; static inundation is event-total.
- Terrain resolution is requested grid spacing (30–5000 m under the current
  terrain-analysis API), not guaranteed source DEM detail.

The panel exposes a typed `parameters()` snapshot and a `parametersChanged()`
signal separate from geographic selection changes. The pure C++ parameter
validation checks numerical inputs and current scalar API bounds. It does
not estimate grid cell counts or enforce resource quotas.

## Running a simulation

Configure Hydrology under Settings. Run Simulation is enabled when the verified
server is reachable, the area is complete and inputs are valid. This GUI does
not send credentials. The existing direct/WireGuard route and URL prefix are
used for every request. The server fetches DEM elevations from its Map service;
the GUI never sends renderer terrain tiles.

The submitted event is a snapshot. Controls are locked while the workflow is
running; switching map modes does not stop it. A run creates a terrain envelope
around the rainfall bounding box (10% of each span per side, at least two
nominal cells, clipped to supported WGS84 bounds). Rain falls only in the exact
closed polygon. This is not a watershed delineation: water can flow out of the
limited terrain domain and upstream/downstream context can be missing.

The GUI submits and polls four existing asynchronous API stages:

1. POST /v1/jobs, poll the returned job UUID.
2. POST /v1/jobs/{job}/rainfall-scenario-tasks, poll the task UUID and capture
   the completed scenario UUID.
3. POST /v1/jobs/{job}/rainfall-scenarios/{scenario}/redistribution,
   poll /status until its cache is ready.
4. POST /v1/jobs/{job}/rainfall-scenarios/{scenario}/inundation,
   poll /status until its cache is ready.

Cancel Simulation stops advancement and requests cooperative cancellation of the
current task. A pending submission is allowed to return its ID first. A
completed phase is never deleted. The client does not retry POST automatically;
if a connection changes or a submission response is lost, the workflow reports
failure and server work may still continue. Known terrain IDs remain visible.
The GUI does not yet persist or restore job handles across application restarts.
The server retains completed terrain/scenario artifacts.

The final result retains the server endpoint, terrain metadata, rainfall
scenario and inundation status in memory for the visualization layer.
A completed model can report no available depth raster (unresolved partial
merge). This must never be treated as zero depth. Conditional pond allocation
is reported. This is a static terrain screening model, not a flood forecast or
time-dependent flow simulation; velocity and playback will require additional
solver work.

## Standing-water depth visualization (2D)

After a completed available depth result, the GUI uses the same Hydrology
connection to retrieve the float32 little-endian depth raster in sequential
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
A failed or canceled download can be retried without resubmitting simulation.
A new run clears the old display, and leaving Drainage Editor hides it.

The engineering layer draws original DEM mesh quads in the shared bgfx
2D map overlay and globe raster overlay. At overview zoom it draws the
maximum of each coarse block. The map legend identifies the corner maximum
display. The engineering grid uses the same quad geometry.
The visible draw list is bounded independently of solver resource limits.
The downloaded result determines a fixed 0-to-global-maximum scale in metres,
so panning/zooming never changes its color meaning. Dry cells are transparent.
The Distribution Monitor's existing color palettes, flip option and opacity
control are reused; the map overlay has a matching continuous ramp legend.
A zero-depth result is explicitly labeled as no standing water.

The controls apply to the last run, independent of the currently drawn
selection. Globe heatmaps reuse the terrain-draped tile overlay so they
follow the retained terrain. Flow velocity and time-dependent playback remain
unavailable with this static solver. Large results need RAM for the source
grid and maximum-depth overview; viewport-driven streaming is future work.
