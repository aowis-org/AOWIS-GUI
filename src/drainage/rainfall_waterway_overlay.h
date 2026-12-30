#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_selection_overlay.h"
#include "drainage/rainfall_waterway_arrows.h"
#include "drainage/rainfall_waterway_lines.h"
#include "drainage/rainfall_waterway_sight.h"
#include "drainage/storm_waterways.h"

#include <QRectF>

#include <algorithm>
#include <cmath>
#include <vector>

// Arrows on the waterways (RainfallWaterwayLines) in the direction they flow.
// They look different from the white chevrons of the D8 directions, which show
// single cells.
namespace RainfallWaterwayOverlay
{
inline constexpr quint32 Blue = RainfallWaterwayLines::Blue;
inline constexpr quint32 White = 0xffffffff;
// Only a tilted globe pushes arrows closer together than this; those with less
// upstream land are left out there.
inline constexpr double ArrowDistancePixels = 22.0;

inline void drawArrow(MapBgfxHudCanvas *canvas, const QPointF &centre, const QPointF &direction, double length)
{
    const QPointF across(-direction.y(), direction.x());
    const auto shape = [&](double grow, quint32 color)
    {
        const QPointF tip = centre + direction * (0.5 * length + 1.7 * grow);
        const QPointF base = centre - direction * (0.5 * length + grow);
        const QPointF notch = centre - direction * (0.22 * length + 0.6 * grow);
        const QPointF side = across * (0.42 * length + 1.5 * grow);
        for (const QPointF &corner : {base + side, base - side})
            canvas->fillTriangle({tip.x(), tip.y()}, {corner.x(), corner.y()}, {notch.x(), notch.y()}, color);
    };
    shape(1.5, White);
    shape(0.0, Blue);
}

// They hardly grow with the scale of the lines, just enough to stand out from
// a wide one. On the globe (with a sight), those out of sight are left out, and
// mountains, vehicles and all else in front hide them.
inline void drawArrows(MapBgfxHudCanvas *canvas, const std::vector<RainfallWaterwayArrows::Arrow> &arrows,
                       double usual_area, double line_scale, const QSizeF &viewport,
                       const RainfallSelectionOverlay::Project &project,
                       const RainfallWaterwaySight *sight = nullptr)
{
    if (!canvas || viewport.isEmpty()) return;
    const double arrow_scale = 1.0 + 0.1 * (line_scale - 1.0);
    const QRectF screen(QPointF(), viewport);
    SpacedPoints spaced(ArrowDistancePixels);
    for (std::size_t i = 0; i < arrows.size(); ++i)
    {
        if (sight != nullptr && !sight->needsArrow(i)) continue;
        const RainfallWaterwayArrows::Arrow &arrow = arrows[i];
        QPointF centre, behind, ahead;
        if (!project(arrow.centre, &centre) || !project(arrow.behind, &behind) || !project(arrow.ahead, &ahead))
            continue;
        // On the globe, points beside the screen can be anywhere.
        if (!screen.adjusted(-100.0, -100.0, 100.0, 100.0).contains(centre)) continue;
        const QPointF direction = ahead - behind;
        const double distance = std::hypot(direction.x(), direction.y());
        if (!std::isfinite(distance) || distance < 0.5) continue;
        // Also those just outside, so that nothing changes at the edge.
        if (!spaced.add(centre) || !screen.contains(centre)) continue;
        if (sight != nullptr) canvas->beginGroundMark(arrow.centre.longitude, arrow.centre.latitude);
        drawArrow(canvas, centre, direction / distance,
                  RainfallWaterwayLines::arrowLength(arrow.area, usual_area) * arrow_scale);
    }
    canvas->endGroundMark();
}

// What the map shows, for reading the waterways there.
inline StormWaterways::View viewOf(const MapBgfx2d::Camera &camera, double reference_longitude)
{
    const double half_width = camera.viewport_width * 0.5 / camera.world_pixels;
    const double half_height = camera.viewport_height * 0.5 / camera.world_pixels;
    // On the world copy where the result is drawn.
    const double middle = MapBgfx2d::wrapNearest(camera.center.x, (reference_longitude + 180.0) / 360.0);
    StormWaterways::View view;
    view.west = (middle - half_width) * 360.0 - 180.0;
    view.east = (middle + half_width) * 360.0 - 180.0;
    view.north = Rainfall::latitudeAtY(std::max(0.0, camera.center.y - half_height));
    view.south = Rainfall::latitudeAtY(std::min(1.0, camera.center.y + half_height));
    constexpr double EquatorMetres = 40075016.686;
    constexpr double RadiansPerDegree = 3.14159265358979323846 / 180.0;
    view.metres_per_pixel = EquatorMetres / camera.world_pixels
        * std::cos(Rainfall::latitudeAtY(std::clamp(camera.center.y, 0.0, 1.0)) * RadiansPerDegree);
    return view;
}
}
