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

Rainfall parameters, job execution, persistent scenarios and result heatmaps
are not part of this patch. The next stage can serialize the selection's
closedRing() as a WGS84 GeoJSON Polygon.
