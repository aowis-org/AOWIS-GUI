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

Job execution, persistent scenarios and result heatmaps remain unimplemented.
The next stage can serialize the selection's `closedRing()` as a WGS84 GeoJSON
Polygon and use the panel's parameter snapshot for terrain and rainfall jobs.
