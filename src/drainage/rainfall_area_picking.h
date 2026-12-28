#pragma once

#include "drainage/rainfall_area_selection.h"

#include <QPointF>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>

// Which corner or edge of the rainfall area the pointer means, in logical
// pixels of the drawn map. Independent of the renderer: the caller projects.
namespace RainfallAreaPicking
{
using Project = std::function<bool(RainfallArea::Point, QPointF *)>;

constexpr double NodeRadius = 10.0;
// How near to the outline of a storm the pointer means that storm.
constexpr double OutlineRadius = 6.0;

inline double distance(const QPointF &a, const QPointF &b)
{
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

inline double segmentDistance(const QPointF &p, const QPointF &a, const QPointF &b)
{
    const QPointF delta = b - a;
    const double squared = QPointF::dotProduct(delta, delta);
    const double t = squared > 0 ? std::clamp(QPointF::dotProduct(p - a, delta) / squared, 0.0, 1.0) : 0.0;
    return distance(p, a + delta * t);
}

// Straight WGS84 edges are curves on the map: visit the sampled, visible
// pieces, the same ones for drawing and picking.
template <typename Visit>
void visitEdge(RainfallArea::Point a, RainfallArea::Point b, const Project &project, bool globe, Visit visit)
{
    const double span = std::max(std::abs(a.longitude - b.longitude), std::abs(a.latitude - b.latitude));
    // Do not join an invalid shape across the date line.
    if (std::abs(a.longitude - b.longitude) >= 180.0) return;
    const int steps = std::clamp(int(std::ceil(span * 4)), globe ? 8 : 1, 64);
    QPointF previous;
    bool previous_valid = project(a, &previous);
    for (int step = 1; step <= steps; ++step)
    {
        const double t = double(step) / steps;
        QPointF next;
        const bool valid = project({a.longitude + t * (b.longitude - a.longitude),
                                    a.latitude + t * (b.latitude - a.latitude)}, &next);
        if (previous_valid && valid) visit(previous, next);
        previous = next;
        previous_valid = valid;
    }
}

inline std::optional<std::size_t> nodeAt(const RainfallArea::Ring &ring, const QPointF &pointer,
                                         const Project &project)
{
    std::optional<std::size_t> nearest;
    double nearest_distance = NodeRadius;
    for (std::size_t i = 0; i < ring.size(); ++i)
    {
        QPointF node;
        if (!project(ring[i], &node)) continue;
        const double d = distance(node, pointer);
        if (d > nearest_distance) continue;
        nearest = i;
        nearest_distance = d;
    }
    return nearest;
}

// From the pointer to the nearest visible piece of a closed ring.
inline double outlineDistance(const RainfallArea::Ring &ring, const QPointF &pointer,
                              const Project &project, bool globe)
{
    double nearest = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < ring.size(); ++i)
        visitEdge(ring[i], ring[(i + 1) % ring.size()], project, globe,
                  [&](const QPointF &a, const QPointF &b) {
                      nearest = std::min(nearest, segmentDistance(pointer, a, b));
                  });
    return nearest;
}

// The start corner of the edge nearest to the pointer. Beyond a corner both
// of its edges are equally near: take one that can be stretched to `point`,
// then the one that needs the smaller detour.
inline std::optional<std::size_t> nearestEdge(const RainfallArea::Selection &selection,
                                              const QPointF &pointer, RainfallArea::Point point,
                                              const Project &project, bool globe)
{
    const RainfallArea::Ring &ring = selection.ring();
    if (ring.empty()) return std::nullopt;
    if (ring.size() < 3) return ring.size() - 1;
    std::vector<double> distances(ring.size(), std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < ring.size(); ++i)
        visitEdge(ring[i], ring[(i + 1) % ring.size()], project, globe,
                  [&](const QPointF &a, const QPointF &b) {
                      distances[i] = std::min(distances[i], segmentDistance(pointer, a, b));
                  });
    const double minimum = *std::min_element(distances.begin(), distances.end());
    if (!std::isfinite(minimum)) return std::nullopt;

    std::optional<std::size_t> best;
    bool best_valid = false;
    double best_detour = 0;
    for (std::size_t i = 0; i < ring.size(); ++i)
    {
        if (distances[i] > minimum + 0.5) continue;
        const bool valid = RainfallArea::validateDraft(selection.extended(point, i)) == RainfallArea::Error::None;
        QPointF a, b;
        const double detour = project(ring[i], &a) && project(ring[(i + 1) % ring.size()], &b)
            ? distance(a, pointer) + distance(pointer, b) - distance(a, b)
            : std::numeric_limits<double>::infinity();
        if (best && (valid != best_valid ? best_valid : detour >= best_detour)) continue;
        best = i;
        best_valid = valid;
        best_detour = detour;
    }
    return best;
}

// Corners can always be grabbed; edges stretch with the free area tool only.
// point: the map position under the pointer, if there is one.
inline RainfallArea::Hover hoverAt(const RainfallArea::Selection &selection, const QPointF &pointer,
                                   const std::optional<RainfallArea::Point> &point,
                                   const Project &project, bool globe)
{
    using RainfallArea::Hover;
    if (const std::optional<std::size_t> node = nodeAt(selection.ring(), pointer, project))
        return {Hover::Kind::Node, *node, selection.ring()[*node], RainfallArea::Error::None};
    if (selection.mode() != RainfallArea::Mode::Polygon || !point) return {};
    if (const std::optional<std::size_t> edge = nearestEdge(selection, pointer, *point, project, globe))
        return {Hover::Kind::Edge, *edge, *point, RainfallArea::Error::None};
    return {};
}
}
