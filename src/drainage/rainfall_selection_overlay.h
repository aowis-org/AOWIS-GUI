#pragma once

#include "drainage/rainfall_area_picking.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"
#include "map/bgfx/map_bgfx_2d_projection.h"
#include <QPointF>
#include <QSizeF>

namespace RainfallSelectionOverlay
{
using RainfallAreaPicking::Project;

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

inline void drawEdge(MapBgfxHudCanvas *canvas, RainfallArea::Point a, RainfallArea::Point b,
                     const QSizeF &viewport, const Project &project, bool globe,
                     quint32 outline, quint32 color, double width = 2.0)
{
    // Sample WGS84 edges on the actual drawn globe, not a second camera.
    RainfallAreaPicking::visitEdge(a, b, project, globe, [&](QPointF p, QPointF q) {
        if (!clip(p, q, viewport)) return;
        canvas->line(p.x(), p.y(), q.x(), q.y(), width + 2.0, outline);
        canvas->line(p.x(), p.y(), q.x(), q.y(), width, color);
    });
}

// A storm that is not being edited: thin and without corners.
inline void drawOutline(MapBgfxHudCanvas *canvas, const RainfallArea::Ring &ring,
                        const QSizeF &viewport, const Project &project, bool globe, bool hovered)
{
    if (!canvas) return;
    constexpr quint32 Outline = 0x90102733;
    constexpr quint32 Blue = 0xd058c9ff;
    constexpr quint32 Amber = 0xffffb52e;
    for (std::size_t i = 0; i < ring.size(); ++i)
        drawEdge(canvas, ring[i], ring[(i + 1) % ring.size()], viewport, project, globe,
                 Outline, hovered ? Amber : Blue, hovered ? 2.0 : 1.0);
}

// The area of a run, where the present one differs from it.
inline void drawDashed(MapBgfxHudCanvas *canvas, const RainfallArea::Ring &ring,
                       const QSizeF &viewport, const Project &project, bool globe)
{
    if (!canvas) return;
    constexpr double Dash = 7.0;
    constexpr double Period = 12.0;
    constexpr quint32 Outline = 0x90102733;
    constexpr quint32 White = 0xe0ffffff;
    for (std::size_t i = 0; i < ring.size(); ++i)
    {
        // Counted from the corner, so that the dashes stay put while panning.
        double travelled = 0;
        RainfallAreaPicking::visitEdge(ring[i], ring[(i + 1) % ring.size()], project, globe,
                                       [&](const QPointF &a, const QPointF &b) {
            const double length = RainfallAreaPicking::distance(a, b);
            const double start = travelled;
            travelled += length;
            QPointF p = a, q = b;
            if (!(length > 0) || !clip(p, q, viewport)) return;
            const QPointF direction = (b - a) / length;
            const double first = RainfallAreaPicking::distance(a, p);
            const double last = RainfallAreaPicking::distance(a, q);
            for (double dash = std::floor((start + first) / Period) * Period - start; dash < last; dash += Period)
            {
                const double from = std::max(dash, first), to = std::min(dash + Dash, last);
                if (from >= to) continue;
                const QPointF s = a + direction * from, e = a + direction * to;
                canvas->line(s.x(), s.y(), e.x(), e.y(), 3.0, Outline);
                canvas->line(s.x(), s.y(), e.x(), e.y(), 1.5, White);
            }
        });
    }
}

inline void draw(MapBgfxHudCanvas *canvas, const RainfallArea::Selection &selection,
                 const QSizeF &viewport, const Project &project, bool globe)
{
    using RainfallArea::Hover;
    const RainfallArea::Ring &ring = selection.ring();
    if (ring.empty() || !canvas) return;
    constexpr quint32 Outline = 0xff102733;
    constexpr quint32 Blue = 0xff58c9ff;
    constexpr quint32 Amber = 0xffffb52e;
    constexpr quint32 Red = 0xffff5252;
    // The edge being stretched, still drawn faintly at its present place.
    constexpr quint32 FaintOutline = 0x50102733;
    constexpr quint32 FaintBlue = 0x7058c9ff;

    const Hover &hover = selection.hover();
    const bool stretching = hover.kind == Hover::Kind::Edge;
    const bool closed = ring.size() >= 3;
    const quint32 color = selection.dragging() && selection.error() != RainfallArea::Error::None ? Red : Blue;
    const quint32 stretch_color = hover.error == RainfallArea::Error::None ? Amber : Red;
    const std::size_t edges = closed ? ring.size() : ring.size() - 1;
    for (std::size_t i = 0; i < edges; ++i)
    {
        const bool faint = stretching && closed && i == hover.index;
        drawEdge(canvas, ring[i], ring[(i + 1) % ring.size()], viewport, project, globe,
                 faint ? FaintOutline : Outline, faint ? FaintBlue : color);
    }
    if (stretching)
    {
        drawEdge(canvas, ring[hover.index], hover.point, viewport, project, globe, Outline, stretch_color);
        if (ring.size() > 1)
            drawEdge(canvas, hover.point, ring[(hover.index + 1) % ring.size()], viewport, project, globe,
                     Outline, stretch_color);
    }

    const auto drawNode = [&](RainfallArea::Point point, double radius, quint32 fill) {
        QPointF p;
        if (project(point, &p) && p.x() >= -8 && p.x() <= viewport.width() + 8
            && p.y() >= -8 && p.y() <= viewport.height() + 8)
        {
            canvas->fillCircle(p.x(), p.y(), radius + 1.5, Outline);
            canvas->fillCircle(p.x(), p.y(), radius, fill);
        }
    };
    for (std::size_t i = 0; i < ring.size(); ++i)
    {
        const bool hovered = hover.kind == Hover::Kind::Node && i == hover.index;
        drawNode(ring[i], hovered ? 6.0 : 4.0, hovered ? Amber : color);
    }
    if (stretching) drawNode(hover.point, 3.0, stretch_color);
}

// Keeps the entire area on the same geographic world copy.
inline Project projector2d(const RainfallArea::Ring &ring, const MapBgfx2d::Camera &camera)
{
    const double reference = ring.empty() ? camera.center.x : MapBgfx2d::wrapNearest(
        MapBgfx2d::worldFromWgs84(ring.front().longitude, ring.front().latitude).x, camera.center.x);
    return [camera, reference](RainfallArea::Point point, QPointF *out) {
        const MapBgfx2d::WorldPoint world = MapBgfx2d::worldFromWgs84(point.longitude, point.latitude);
        const double x = MapBgfx2d::wrapNearest(world.x, reference);
        *out = QPointF(camera.viewport_width * 0.5 + (x - camera.center.x) * camera.world_pixels,
                       camera.viewport_height * 0.5 + (world.y - camera.center.y) * camera.world_pixels);
        return true;
    };
}

inline void draw2d(MapBgfxHudCanvas *canvas, const RainfallArea::Selection &selection,
                   const MapBgfx2d::Camera &camera, const QSizeF &viewport)
{
    draw(canvas, selection, viewport, projector2d(selection.ring(), camera), false);
}
}
