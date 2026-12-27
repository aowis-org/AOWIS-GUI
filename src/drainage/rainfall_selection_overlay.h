#pragma once

#include "drainage/rainfall_area_selection.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"
#include "map/bgfx/map_bgfx_2d_projection.h"
#include <QPointF>
#include <QSizeF>
#include <functional>

namespace RainfallSelectionOverlay
{
using Project = std::function<bool(RainfallArea::Point, QPointF *)>;

// Clip in logical pixels before emitting HUD triangles. At high zoom a
// geographically valid, offscreen polygon can project billions of pixels away.
inline bool clip(QPointF &a, QPointF &b, const QSizeF &viewport)
{
    if (!std::isfinite(a.x()) || !std::isfinite(a.y()) ||
        !std::isfinite(b.x()) || !std::isfinite(b.y())) return false;
    const QPointF delta = b - a;
    double lo = 0, hi = 1;
    const auto boundary = [&](double p, double q) {
        if (p == 0) return q >= 0;
        const double t = q / p;
        if (p < 0) lo = std::max(lo, t);
        else hi = std::min(hi, t);
        return lo <= hi;
    };
    constexpr double margin = 6;
    if (!boundary(-delta.x(), a.x() + margin) ||
        !boundary(delta.x(), viewport.width() + margin - a.x()) ||
        !boundary(-delta.y(), a.y() + margin) ||
        !boundary(delta.y(), viewport.height() + margin - a.y())) return false;
    b = a + delta * hi;
    a += delta * lo;
    return true;
}

inline void draw(MapBgfxHudCanvas *canvas, const RainfallArea::Selection &selection,
                 const QSizeF &viewport, const Project &project, bool globe)
{
    const bool draft = !selection.draft().empty();
    const auto &ring = draft ? selection.draft() : selection.completed();
    if (ring.empty() || !canvas) return;
    const bool closed = !draft || selection.mode() == RainfallArea::Mode::Rectangle;
    constexpr quint32 Outline = 0xff102733;
    constexpr quint32 Blue = 0xff58c9ff;
    const std::size_t edges = closed ? ring.size() : ring.size() - 1;
    for (std::size_t i = 0; i < edges && ring.size() > 1; ++i)
    {
        const auto a = ring[i], b = ring[(i + 1) % ring.size()];
        const double span = std::max(std::abs(a.longitude - b.longitude),
                                     std::abs(a.latitude - b.latitude));
        // Do not join an invalid draft across the date line.
        if (std::abs(a.longitude - b.longitude) >= 180.0) continue;
        // Sample WGS84 edges on the actual drawn globe, not a second camera.
        const int steps = std::clamp(int(std::ceil(span * 4)), globe ? 8 : 1, 64);
        QPointF previous;
        bool previous_valid = project(a, &previous);
        for (int step = 1; step <= steps; ++step)
        {
            const double t = double(step) / steps;
            QPointF next;
            const bool valid = project({a.longitude + t * (b.longitude - a.longitude),
                                        a.latitude + t * (b.latitude - a.latitude)}, &next);
            if (previous_valid && valid)
            {
                QPointF p = previous, q = next;
                if (clip(p, q, viewport))
                {
                    canvas->line(p.x(), p.y(), q.x(), q.y(), 4.0, Outline);
                    canvas->line(p.x(), p.y(), q.x(), q.y(), 2.0, Blue);
                }
            }
            previous = next;
            previous_valid = valid;
        }
    }
    for (auto vertex : ring)
    {
        QPointF p;
        if (project(vertex, &p) && p.x() >= -5 && p.x() <= viewport.width() + 5
            && p.y() >= -5 && p.y() <= viewport.height() + 5)
        {
            canvas->fillCircle(p.x(), p.y(), 4.5, Outline);
            canvas->fillCircle(p.x(), p.y(), 3.0, Blue);
        }
    }
}

inline void draw2d(MapBgfxHudCanvas *canvas, const RainfallArea::Selection &selection,
                   const MapBgfx2d::Camera &camera, const QSizeF &viewport)
{
    const auto &ring = selection.draft().empty() ? selection.completed() : selection.draft();
    if (ring.empty()) return;
    const auto anchor = MapBgfx2d::worldFromWgs84(ring.front().longitude, ring.front().latitude);
    const double reference = MapBgfx2d::wrapNearest(anchor.x, camera.center.x);
    draw(canvas, selection, viewport, [&](RainfallArea::Point point, QPointF *out) {
        auto world = MapBgfx2d::worldFromWgs84(point.longitude, point.latitude);
        // Keep the entire polygon on the same geographic world copy.
        world.x = MapBgfx2d::wrapNearest(world.x, reference);
        *out = QPointF(camera.viewport_width * 0.5 + (world.x - camera.center.x) * camera.world_pixels,
                       camera.viewport_height * 0.5 + (world.y - camera.center.y) * camera.world_pixels);
        return true;
    }, false);
}
}
