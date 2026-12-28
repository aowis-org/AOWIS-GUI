#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_selection_overlay.h"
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
inline constexpr double ArrowSpacingPixels = 75.0;
inline constexpr double SlotPixels = 28.0;

// Grows with every tenfold area, so that rivers stand out from brooks.
inline double arrowLength(double area, double minimum_area)
{
    const double decades = area > 0.0 && minimum_area > 0.0 ? std::log10(area / minimum_area) : 0.0;
    return std::clamp(10.0 + 3.0 * decades, 10.0, 19.0);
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
// stand out from a wide line.
inline void draw(MapBgfxHudCanvas *canvas, const std::vector<StormWaterways::Line> &waterways,
                 double minimum_area, double line_scale, const QSizeF &viewport,
                 const RainfallSelectionOverlay::Project &project)
{
    if (!canvas || viewport.isEmpty()) return;
    struct Step
    {
        QPointF from;
        QPointF to;
        // Along the whole line, up to from.
        double travelled = 0.0;
        double area = 0.0;
    };
    struct Arrow
    {
        QPointF centre;
        QPointF direction;
        double length = 0.0;
    };
    const int columns = std::max(1, int(std::ceil(viewport.width() / SlotPixels)));
    const int rows = std::max(1, int(std::ceil(viewport.height() / SlotPixels)));
    std::vector<bool> used(std::size_t(columns) * std::size_t(rows), false);
    const QRectF screen(QPointF(), viewport);
    std::vector<Step> steps;
    std::vector<Arrow> arrows;
    struct Piece
    {
        QPointF from;
        QPointF to;
        double before = 0.0;
        double after = 0.0;
        double width = 0.0;
    };
    std::vector<Piece> pieces;
    const double arrow_scale = 1.0 + 0.1 * (line_scale - 1.0);
    for (const StormWaterways::Line &waterway : waterways)
    {
        steps.clear();
        double travelled = 0.0;
        QPointF previous;
        bool previous_valid = false;
        for (std::size_t i = 0; i < waterway.points.size(); ++i)
        {
            QPointF next;
            const bool valid = project(waterway.points[i], &next)
                && std::isfinite(next.x()) && std::isfinite(next.y());
            if (valid && previous_valid)
            {
                const double length = RainfallAreaPicking::distance(previous, next);
                // Shorter than a pixel says nothing about the direction.
                if (length < 1.0 && i + 1 < waterway.points.size()) continue;
                if (length > 0.0)
                    steps.push_back({previous, next, travelled, waterway.upstream_area[i]});
                travelled += length;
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
            piece.width = arrowLength(step.area, minimum_area) * 0.16 * line_scale;
            pieces.push_back(piece);
        }
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            const Step &step = steps[i];
            QPointF a = step.from, b = step.to;
            if (!RainfallSelectionOverlay::clip(a, b, viewport)) continue;
            const QPointF along = step.to - step.from;
            const double length = std::hypot(along.x(), along.y());
            // Counted from the source, so that the arrows stay put while panning.
            const double first = step.travelled + RainfallAreaPicking::distance(step.from, a);
            const double last = step.travelled + RainfallAreaPicking::distance(step.from, b);
            for (double at = (std::ceil(first / ArrowSpacingPixels - 0.5) + 0.5) * ArrowSpacingPixels;
                 at < last; at += ArrowSpacingPixels)
            {
                const QPointF centre = step.from + along * ((at - step.travelled) / length);
                if (!screen.contains(centre)) continue;
                const int column = std::clamp(int(centre.x() / SlotPixels), 0, columns - 1);
                const int row = std::clamp(int(centre.y() / SlotPixels), 0, rows - 1);
                bool free = true;
                for (int y = std::max(0, row - 1); y <= std::min(rows - 1, row + 1); ++y)
                    for (int x = std::max(0, column - 1); x <= std::min(columns - 1, column + 1); ++x)
                        free = free && !used[std::size_t(y) * std::size_t(columns) + std::size_t(x)];
                // The largest waterways come first and keep their arrows.
                if (!free) continue;
                used[std::size_t(row) * std::size_t(columns) + std::size_t(column)] = true;
                // Over its own length the arrow follows the stream, not one short piece of it.
                const double size = arrowLength(step.area, minimum_area) * arrow_scale;
                std::size_t behind = i, ahead = i;
                while (behind > 0 && steps[behind].travelled > at - size * 0.5) --behind;
                while (ahead + 1 < steps.size() && steps[ahead + 1].travelled < at + size * 0.5) ++ahead;
                QPointF direction = steps[ahead].to - steps[behind].from;
                double distance = std::hypot(direction.x(), direction.y());
                if (distance < 1.0)
                {
                    direction = along;
                    distance = length;
                }
                arrows.push_back({centre, direction / distance, size});
            }
        }
    }
    // All edges first, so that none crosses the water where waterways meet.
    for (const Piece &piece : pieces)
        drawPiece(canvas, piece.from, piece.to, piece.before, piece.after, piece.width + 1.4, 0x90ffffff);
    for (const Piece &piece : pieces)
        drawPiece(canvas, piece.from, piece.to, piece.before, piece.after, piece.width, Blue);
    for (const Arrow &arrow : arrows)
        drawArrow(canvas, arrow.centre, arrow.direction, arrow.length);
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
