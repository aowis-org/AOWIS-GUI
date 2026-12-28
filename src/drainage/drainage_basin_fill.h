#pragma once

#include "drainage/rainfall_area_picking.h"
#include "map/bgfx/map_bgfx_2d_projection.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"

#include <QImage>
#include <QPointF>
#include <QSizeF>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

// The tint inside the outline of a drainage basin. The outline has up to some
// ten thousand corners, holes, and corners that touch each other, so it is
// filled row by row instead of being cut into triangles.
namespace DrainageBasinFill
{
using Rings = std::vector<std::vector<QPointF>>;

// Calls visit(row, from, to) for everything inside the rings, holes left out,
// along the middle of rows of the given height. Limited to the area.
template <typename Visit>
void visitSpans(const Rings &rings, const QSizeF &area, double row_height, Visit visit)
{
    const int rows = int(std::ceil(area.height() / row_height));
    std::vector<std::pair<int, double>> crossings;
    for (const std::vector<QPointF> &ring : rings)
        for (std::size_t i = 0; i < ring.size(); ++i)
        {
            QPointF a = ring[i], b = ring[(i + 1) % ring.size()];
            if (a.y() > b.y()) std::swap(a, b);
            // Rows whose middle is in [a.y, b.y), so that a corner counts once.
            const auto rowFrom = [&](double y) {
                return int(std::clamp(std::ceil(y / row_height - 0.5), 0.0, double(rows)));
            };
            const int end = rowFrom(b.y());
            for (int row = rowFrom(a.y()); row < end; ++row)
            {
                const double t = ((row + 0.5) * row_height - a.y()) / (b.y() - a.y());
                crossings.push_back({row, std::clamp(a.x() + t * (b.x() - a.x()), 0.0, area.width())});
            }
        }
    std::sort(crossings.begin(), crossings.end());
    for (std::size_t i = 0; i + 1 < crossings.size(); i += 2)
        if (crossings[i].second < crossings[i + 1].second)
            visit(crossings[i].first, crossings[i].second, crossings[i + 1].second);
}

// On the 2D map. The border hides that the rows end in small steps.
inline void draw(MapBgfxHudCanvas *canvas, const std::vector<RainfallArea::Ring> &basin,
                 const QSizeF &viewport, const RainfallAreaPicking::Project &project, quint32 color)
{
    if (!canvas || viewport.isEmpty()) return;
    // All overlays share one list of limited size.
    constexpr double MaximumCrossings = 40000.0;
    constexpr double RowHeight = 2.0;
    Rings rings;
    double climbed = 0.0;
    for (const RainfallArea::Ring &corners : basin)
    {
        std::vector<QPointF> ring;
        ring.reserve(corners.size());
        for (const RainfallArea::Point &corner : corners)
        {
            QPointF point;
            if (!project(corner, &point)) return;
            ring.push_back(point);
        }
        for (std::size_t i = 0; i < ring.size(); ++i)
            climbed += std::abs(std::clamp(ring[i].y(), 0.0, viewport.height())
                                - std::clamp(ring[(i + 1) % ring.size()].y(), 0.0, viewport.height()));
        rings.push_back(std::move(ring));
    }
    const double height = std::max(RowHeight, climbed / MaximumCrossings);
    visitSpans(rings, viewport, height, [&](int row, double from, double to) {
        const double y = (row + 0.5) * height;
        canvas->line(from, y, to, y, height, color);
    });
}

// On the unit square of the web Mercator map.
inline Rings worldRings(const std::vector<RainfallArea::Ring> &basin)
{
    Rings rings;
    for (const RainfallArea::Ring &corners : basin)
    {
        std::vector<QPointF> ring;
        ring.reserve(corners.size());
        for (const RainfallArea::Point &corner : corners)
        {
            const MapBgfx2d::WorldPoint world = MapBgfx2d::worldFromWgs84(corner.longitude, corner.latitude);
            ring.push_back(QPointF(world.x, world.y));
        }
        rings.push_back(std::move(ring));
    }
    return rings;
}

// For the globe, whose map tiles follow the terrain: the heatmap's tile, which
// may be null, at its opacity and with the tint on top. Null when both are empty.
inline QImage tile(QImage heatmap, double heatmap_opacity, const Rings &world_rings,
                   int zoom, int x, int y, quint32 color)
{
    constexpr int Size = 256;
    const double scale = std::ldexp(double(Size), zoom);
    Rings rings = world_rings;
    double left = Size, top = Size, right = 0.0, bottom = 0.0;
    for (std::vector<QPointF> &ring : rings)
        for (QPointF &point : ring)
        {
            point = QPointF(point.x() * scale - double(x) * Size, point.y() * scale - double(y) * Size);
            left = std::min(left, point.x());
            top = std::min(top, point.y());
            right = std::max(right, point.x());
            bottom = std::max(bottom, point.y());
        }
    if (!heatmap.isNull())
    {
        const int factor = int(std::lround(std::clamp(heatmap_opacity, 0.0, 1.0) * 255.0));
        for (int row = 0; row < heatmap.height(); ++row)
        {
            uchar *pixel = heatmap.scanLine(row);
            for (int i = 0; i < heatmap.width() * 4; ++i)
                pixel[i] = uchar(pixel[i] * factor / 255);
        }
    }
    if (left >= Size || top >= Size || right <= 0.0 || bottom <= 0.0)
        return heatmap;
    if (heatmap.isNull())
    {
        heatmap = QImage(Size, Size, QImage::Format_RGBA8888_Premultiplied);
        if (heatmap.isNull()) return heatmap;
        heatmap.fill(Qt::transparent);
    }
    const double red = double((color >> 16) & 0xffu), green = double((color >> 8) & 0xffu),
                 blue = double(color & 0xffu), alpha = double(color >> 24) / 255.0;
    visitSpans(rings, QSizeF(Size, Size), 1.0, [&](int row, double from, double to) {
        uchar *line = heatmap.scanLine(row);
        for (int column = int(from); column < Size && column < to; ++column)
        {
            // Pixels at the ends are covered in part.
            const double covered = alpha * (std::min(to, column + 1.0) - std::max(from, double(column)));
            uchar *pixel = line + column * 4;
            const auto blend = [&](uchar &value, double tint) {
                value = uchar(std::lround(std::min(255.0, tint * covered + value * (1.0 - covered))));
            };
            blend(pixel[0], red);
            blend(pixel[1], green);
            blend(pixel[2], blue);
            blend(pixel[3], 255.0);
        }
    });
    return heatmap;
}
}
