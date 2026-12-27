#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

// The selection is geographical, independent of the camera and renderer.
// Rings omit the repeated closing vertex internally; closedRing() is ready
// for GeoJSON longitude/latitude serialization.
namespace RainfallArea
{
struct Point
{
    double longitude = 0.0;
    double latitude = 0.0;
    bool operator==(const Point &) const = default;
};
using Ring = std::vector<Point>;
enum class Mode { Idle, Rectangle, Polygon };
enum class Error { None, InvalidCoordinate, TooFewVertices, InvalidShape, Antimeridian };

inline bool validPoint(Point p)
{
    return std::isfinite(p.longitude) && std::isfinite(p.latitude)
        && p.longitude >= -180.0 && p.longitude <= 180.0
        && p.latitude >= -85.0 && p.latitude <= 85.0;
}

inline long double orientation(Point a, Point b, Point c)
{
    return (static_cast<long double>(b.longitude) - a.longitude)
             * (static_cast<long double>(c.latitude) - a.latitude)
         - (static_cast<long double>(b.latitude) - a.latitude)
             * (static_cast<long double>(c.longitude) - a.longitude);
}

inline bool onSegment(Point a, Point b, Point p)
{
    return orientation(a, b, p) == 0
        && p.longitude >= std::min(a.longitude, b.longitude)
        && p.longitude <= std::max(a.longitude, b.longitude)
        && p.latitude >= std::min(a.latitude, b.latitude)
        && p.latitude <= std::max(a.latitude, b.latitude);
}

inline bool intersects(Point a, Point b, Point c, Point d)
{
    const auto x = orientation(a, b, c), y = orientation(a, b, d);
    const auto z = orientation(c, d, a), w = orientation(c, d, b);
    if (((x > 0 && y < 0) || (x < 0 && y > 0))
        && ((z > 0 && w < 0) || (z < 0 && w > 0)))
        return true;
    return onSegment(a, b, c) || onSegment(a, b, d)
        || onSegment(c, d, a) || onSegment(c, d, b);
}

inline Error validate(const Ring &ring)
{
    if (ring.size() < 3) return Error::TooFewVertices;
    double west = 180, east = -180;
    for (Point p : ring)
    {
        if (!validPoint(p)) return Error::InvalidCoordinate;
        west = std::min(west, p.longitude);
        east = std::max(east, p.longitude);
    }
    // AOWIS Hydrology accepts non-antimeridian WGS84 polygons.
    if (east - west >= 180.0) return Error::Antimeridian;
    long double twice_area = 0;
    const auto n = ring.size();
    for (std::size_t i = 0; i < n; ++i)
    {
        const auto next = (i + 1) % n;
        const auto prev = (i + n - 1) % n;
        if (ring[i] == ring[next]) return Error::InvalidShape;
        // Reject overlapping adjacent edges (a reversal along the same line),
        // while allowing ordinary collinear intermediate vertices.
        if (onSegment(ring[prev], ring[i], ring[next]) ||
            onSegment(ring[i], ring[next], ring[prev]))
            return Error::InvalidShape;
        twice_area += orientation(ring[0], ring[i], ring[next]);
        for (std::size_t j = i + 1; j < n; ++j)
        {
            const auto jnext = (j + 1) % n;
            if (j == next || jnext == i) continue;
            if (intersects(ring[i], ring[next], ring[j], ring[jnext]))
                return Error::InvalidShape;
        }
    }
    return twice_area == 0 ? Error::InvalidShape : Error::None;
}

inline Ring rectangle(Point a, Point b)
{
    const double west = std::min(a.longitude, b.longitude);
    const double east = std::max(a.longitude, b.longitude);
    const double south = std::min(a.latitude, b.latitude);
    const double north = std::max(a.latitude, b.latitude);
    return {{west, south}, {east, south}, {east, north}, {west, north}};
}

class Selection
{
public:
    explicit Selection(std::function<void()> changed = {}) : changed(std::move(changed)) {}
    Mode mode() const { return current_mode; }
    Error error() const { return current_error; }
    bool dragging() const { return rectangle_drag; }
    const Ring &completed() const { return committed; }
    const Ring &draft() const { return pending; }
    Ring closedRing() const
    {
        Ring result = committed;
        if (!result.empty()) result.push_back(result.front());
        return result;
    }

    void start(Mode mode)
    {
        current_mode = mode;
        current_error = Error::None;
        rectangle_drag = false;
        pending.clear();
        notify();
    }

    void cancel() { start(Mode::Idle); }
    void clear()
    {
        committed.clear();
        cancel();
    }
    void invalidPick()
    {
        current_error = Error::InvalidCoordinate;
        notify();
    }

    void beginRectangle(Point p)
    {
        if (current_mode != Mode::Rectangle) return;
        if (!validPoint(p)) { invalidPick(); return; }
        anchor = p;
        rectangle_drag = true;
        pending = {p};
        current_error = Error::None;
        notify();
    }

    void updateRectangle(Point p)
    {
        if (!rectangle_drag) return;
        if (!validPoint(p)) { invalidPick(); return; }
        Ring candidate = rectangle(anchor, p);
        current_error = validate(candidate);
        pending = current_error == Error::Antimeridian ? Ring{anchor} : std::move(candidate);
        notify();
    }

    void finishRectangle(Point p)
    {
        if (!rectangle_drag) return;
        if (!validPoint(p))
        {
            abandonDrag();
            invalidPick();
            return;
        }
        pending = rectangle(anchor, p);
        rectangle_drag = false;
        current_error = validate(pending);
        if (current_error == Error::None) commit();
        else { pending.clear(); notify(); }
    }

    // A cancelled or lost pointer gesture leaves the rectangle tool armed.
    void abandonDrag()
    {
        if (!rectangle_drag) return;
        rectangle_drag = false;
        pending.clear();
        current_error = Error::None;
        notify();
    }

    void addVertex(Point p)
    {
        if (current_mode != Mode::Polygon) return;
        if (!validPoint(p)) { invalidPick(); return; }
        if (!pending.empty() && pending.back() == p) return;
        pending.push_back(p);
        current_error = Error::None;
        notify();
    }

    void undoVertex()
    {
        if (current_mode != Mode::Polygon || pending.empty()) return;
        pending.pop_back();
        current_error = Error::None;
        notify();
    }

    void finishPolygon()
    {
        if (current_mode != Mode::Polygon) return;
        current_error = validate(pending);
        if (current_error == Error::None) commit();
        else notify();
    }

private:
    void commit()
    {
        committed = std::move(pending);
        pending.clear();
        current_mode = Mode::Idle;
        current_error = Error::None;
        rectangle_drag = false;
        notify();
    }
    void notify() const { if (changed) changed(); }

    std::function<void()> changed;
    Mode current_mode = Mode::Idle;
    Error current_error = Error::None;
    Point anchor;
    Ring committed, pending;
    bool rectangle_drag = false;
};
}
