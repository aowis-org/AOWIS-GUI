#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_selection_overlay.h"
#include "drainage/rainfall_waterway_arrows.h"
#include "drainage/rainfall_waterway_sight.h"
#include "drainage/storm_waterways.h"

#include <QRectF>

#include <algorithm>
#include <cmath>
#include <vector>

// The waterways, with arrows in the direction they flow. They look different
// from the white chevrons of the D8 directions, which show single cells.
namespace RainfallWaterwayOverlay
{
inline constexpr quint32 Blue = 0xff0a4fa8;
inline constexpr quint32 White = 0xffffffff;
// Only a tilted globe pushes arrows closer together than this; those with less
// upstream land are left out there.
inline constexpr double ArrowDistancePixels = 22.0;

// Grows with every tenfold area, so that rivers stand out from brooks. The
// usual area is that of the smallest streams shown with the usual detail.
inline double arrowLength(double area, double usual_area)
{
    const double decades = area > 0.0 && usual_area > 0.0 ? std::log10(area / usual_area) : 0.0;
    return std::clamp(10.0 + 3.0 * decades, 10.0, 19.0);
}

// Of a line. Below 1 for streams that only more detail shows. They are many
// and must not cover the map, so they also have no edge and fewer bends.
inline double thinness(double area, double usual_area)
{
    return area > 0.0 && area < usual_area ? std::max(0.4, std::pow(area / usual_area, 0.3)) : 1.0;
}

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

// A piece of a waterway, lengthened where it meets others at an angle: wide
// lines would otherwise show notches there.
inline void drawPiece(MapBgfxHudCanvas *canvas, const QPointF &from, const QPointF &to,
                      double before, double after, double width, quint32 color)
{
    const QPointF along = (to - from) / RainfallAreaPicking::distance(from, to);
    const QPointF a = from - along * (before * width), b = to + along * (after * width);
    canvas->line(a.x(), a.y(), b.x(), b.y(), width, color);
}

// How far a line of width 1 has to go on beyond a bend.
inline double bendExtension(const QPointF &a, const QPointF &b)
{
    const double lengths = std::hypot(a.x(), a.y()) * std::hypot(b.x(), b.y());
    const double cosine = QPointF::dotProduct(a, b) / lengths;
    // Half the tangent of half the angle; no farther than a square end.
    return cosine > 0.0 ? 0.5 * std::sqrt(std::max(0.0, 1.0 - cosine) / (1.0 + cosine)) : 0.5;
}

// line_scale widens the lines. The arrows hardly grow with it, just enough to
// stand out from a wide line. On the globe, what is out of sight is left out.
inline void draw(MapBgfxHudCanvas *canvas, const std::vector<StormWaterways::Line> &waterways,
                 const std::vector<RainfallWaterwayArrows::Arrow> &arrows,
                 double usual_area, double line_scale, const QSizeF &viewport,
                 const RainfallSelectionOverlay::Project &project,
                 const RainfallWaterwaySight *sight = nullptr)
{
    if (!canvas || viewport.isEmpty()) return;
    struct Step
    {
        QPointF from;
        QPointF to;
        double area = 0.0;
    };
    std::vector<Step> steps;
    struct Piece
    {
        QPointF from;
        QPointF to;
        double before = 0.0;
        double after = 0.0;
        double width = 0.0;
        bool edge = true;
    };
    std::vector<Piece> pieces;
    const double arrow_scale = 1.0 + 0.1 * (line_scale - 1.0);
    for (std::size_t line = 0; line < waterways.size(); ++line)
    {
        const StormWaterways::Line &waterway = waterways[line];
        steps.clear();
        QPointF previous;
        bool previous_valid = false;
        for (std::size_t i = 0; i < waterway.points.size(); ++i)
        {
            QPointF next;
            const bool valid = (sight == nullptr || sight->needsPoint(line, i))
                && project(waterway.points[i], &next)
                && std::isfinite(next.x()) && std::isfinite(next.y());
            if (valid && previous_valid)
            {
                const double length = RainfallAreaPicking::distance(previous, next);
                // Shorter than a pixel says nothing about the direction.
                const double shortest = waterway.upstream_area[i] < usual_area ? 3.0 : 1.0;
                if (length < shortest && i + 1 < waterway.points.size()) continue;
                if (length > 0.0)
                    steps.push_back({previous, next, waterway.upstream_area[i]});
            }
            previous = next;
            previous_valid = valid;
        }
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            const Step &step = steps[i];
            Piece piece{step.from, step.to};
            if (!RainfallSelectionOverlay::clip(piece.from, piece.to, viewport)
                || !(RainfallAreaPicking::distance(piece.from, piece.to) > 0.0)) continue;
            const QPointF along = step.to - step.from;
            if (i > 0) piece.before = bendExtension(steps[i - 1].to - steps[i - 1].from, along);
            if (i + 1 < steps.size()) piece.after = bendExtension(along, steps[i + 1].to - steps[i + 1].from);
            piece.width = arrowLength(step.area, usual_area) * 0.16 * line_scale * thinness(step.area, usual_area);
            piece.edge = !(step.area < usual_area);
            pieces.push_back(piece);
        }
    }
    // All edges first, so that none crosses the water where waterways meet.
    for (const Piece &piece : pieces)
        if (piece.edge)
            drawPiece(canvas, piece.from, piece.to, piece.before, piece.after, piece.width + 1.4, 0x90ffffff);
    for (const Piece &piece : pieces)
        drawPiece(canvas, piece.from, piece.to, piece.before, piece.after, piece.width, Blue);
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
        drawArrow(canvas, centre, direction / distance, arrowLength(arrow.area, usual_area) * arrow_scale);
    }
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
