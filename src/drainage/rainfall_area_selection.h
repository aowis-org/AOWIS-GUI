#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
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

// The polygon corners of a rectangle selection, as rectangle() orders them.
inline bool isRectangle(const Ring &ring)
{
    return ring.size() == 4 && ring == rectangle(ring[0], ring[2]);
}

// As validate(), but also accepts the first corners of a free area.
inline Error validateDraft(const Ring &ring)
{
    if (ring.size() >= 3) return validate(ring);
    for (const Point &p : ring)
        if (!validPoint(p)) return Error::InvalidCoordinate;
    if (ring.size() < 2) return Error::None;
    if (ring[0] == ring[1]) return Error::InvalidShape;
    return std::abs(ring[0].longitude - ring[1].longitude) >= 180.0
        ? Error::Antimeridian : Error::None;
}

// What a click at the pointer would do: grab a corner, or stretch the edge
// from corner `index` to the next one out to `point`.
struct Hover
{
    enum class Kind { None, Node, Edge };
    Kind kind = Kind::None;
    std::size_t index = 0;
    Point point;
    Error error = Error::None;
    bool operator==(const Hover &) const = default;
};

// The area is always closed: from three corners on, every step commits a
// valid ring, so there is no finishing step. A tool stays active until it is
// stopped, and stopping keeps the area. Corners can be moved without a tool.
class Selection
{
public:
    // preview_changed: only hover() changed, the area did not.
    explicit Selection(std::function<void()> changed = {}, std::function<void()> preview_changed = {})
        : changed(std::move(changed)), preview_changed(std::move(preview_changed)) {}
    Mode mode() const { return this->current_mode; }
    Error error() const { return this->current_error; }
    const Hover &hover() const { return this->current_hover; }
    bool dragging() const { return this->drag != Drag::None; }
    bool movingNode() const { return this->node_drag; }
    const Ring &completed() const { return this->committed; }
    // Not part of the area: the first two corners of a free area, or the
    // shape of the drag in progress.
    const Ring &draft() const { return this->pending; }
    // The shape on the map.
    const Ring &ring() const { return this->pending.empty() ? this->committed : this->pending; }
    bool canUndo() const { return !dragging() && !this->history.empty(); }
    bool ready() const { return !this->committed.empty() && this->pending.empty() && !dragging(); }
    Ring closedRing() const
    {
        Ring result = this->committed;
        if (!result.empty()) result.push_back(result.front());
        return result;
    }

    // Starting a tool continues with the existing area.
    void start(Mode mode)
    {
        this->current_mode = mode;
        this->current_error = Error::None;
        this->current_hover = {};
        this->pending.clear();
        this->history.clear();
        endDrag();
        notifyChanged();
    }

    void stop() { start(Mode::Idle); }

    // Replaces the area, for example by that of another storm. Not undoable.
    void load(Ring area)
    {
        this->committed = std::move(area);
        stop();
    }

    void clear()
    {
        abandonDrag();
        if (ring().empty()) return;
        remember();
        this->committed.clear();
        this->pending.clear();
        this->current_error = Error::None;
        this->current_hover = {};
        notifyChanged();
    }

    void invalidPick()
    {
        this->current_error = Error::InvalidCoordinate;
        notifyChanged();
    }

    void setHover(Hover hover)
    {
        if (dragging() || hover.index >= ring().size()
            || (hover.kind == Hover::Kind::Edge && this->current_mode != Mode::Polygon))
            hover = {};
        if (hover.kind == Hover::Kind::Edge)
            hover.error = validateDraft(extended(hover.point, hover.index));
        if (hover == this->current_hover) return;
        this->current_hover = hover;
        // The refusal of an earlier click is over once a click would work.
        if (hover.kind == Hover::Kind::Edge && hover.error == Error::None
            && this->current_error != Error::None)
        {
            this->current_error = Error::None;
            notifyChanged();
        }
        else if (this->preview_changed) this->preview_changed();
    }

    // The shape after adding a corner to the edge that starts at `edge`.
    Ring extended(Point p, std::size_t edge) const
    {
        Ring result = ring();
        const std::size_t position = std::min(edge, result.size()) + 1;
        result.insert(result.begin() + std::ptrdiff_t(std::min(position, result.size())), p);
        return result;
    }

    void addVertex(Point p, std::size_t edge)
    {
        if (this->current_mode != Mode::Polygon || dragging()) return;
        if (!validPoint(p)) { invalidPick(); return; }
        if (std::find(ring().begin(), ring().end(), p) != ring().end()) return;
        Ring next = extended(p, edge);
        this->current_error = validateDraft(next);
        if (this->current_error == Error::None) commit(std::move(next));
        else notifyChanged();
    }
    // Continues after the last corner.
    void addVertex(Point p) { addVertex(p, ring().size()); }

    void beginRectangle(Point p)
    {
        if (this->current_mode != Mode::Rectangle || dragging()) return;
        if (!validPoint(p)) { invalidPick(); return; }
        beginDrag(Drag::Rectangle);
        this->anchor = p;
        this->pending = {p};
        notifyChanged();
    }

    // A rectangle stays one, with the opposite corner fixed, unless the free
    // area tool is active.
    void beginMove(std::size_t index)
    {
        if (dragging() || index >= ring().size()) return;
        const Ring shape = ring();
        const bool rectangular = this->current_mode != Mode::Polygon && isRectangle(shape);
        beginDrag(rectangular ? Drag::Rectangle : Drag::Vertex);
        this->node_drag = true;
        this->drag_index = index;
        if (rectangular) this->anchor = shape[(index + 2) % 4];
        this->pending = shape;
        notifyChanged();
    }

    void updateDrag(Point p)
    {
        if (!dragging()) return;
        if (!validPoint(p)) { invalidPick(); return; }
        moveTo(p);
        notifyChanged();
    }

    // An invalid shape is refused: the area stays as it was before the drag.
    void finishDrag(Point p)
    {
        if (!dragging()) return;
        if (!validPoint(p)) { abandonDrag(); invalidPick(); return; }
        moveTo(p);
        Ring next = std::move(this->pending);
        this->pending = std::move(this->before_drag);
        endDrag();
        if (this->current_error == Error::None && next != ring()) commit(std::move(next));
        else notifyChanged();
    }

    // A cancelled or lost pointer gesture leaves the tool active.
    void abandonDrag()
    {
        if (!dragging()) return;
        this->pending = std::move(this->before_drag);
        endDrag();
        this->current_error = Error::None;
        notifyChanged();
    }

    // Takes back the last step since a tool was started or stopped.
    void undo()
    {
        if (!canUndo()) return;
        this->committed = std::move(this->history.back().committed);
        this->pending = std::move(this->history.back().pending);
        this->history.pop_back();
        this->current_error = Error::None;
        this->current_hover = {};
        notifyChanged();
    }

private:
    enum class Drag { None, Rectangle, Vertex };
    struct Step { Ring committed, pending; };

    void beginDrag(Drag kind)
    {
        this->drag = kind;
        this->before_drag = this->pending;
        this->current_error = Error::None;
        this->current_hover = {};
    }
    void endDrag()
    {
        this->drag = Drag::None;
        this->node_drag = false;
        this->before_drag.clear();
    }
    void moveTo(Point p)
    {
        Ring next = this->pending;
        if (this->drag == Drag::Rectangle) next = rectangle(this->anchor, p);
        else next[this->drag_index] = p;
        this->current_error = validateDraft(next);
        this->pending = this->drag == Drag::Rectangle && this->current_error == Error::Antimeridian
            ? Ring{this->anchor} : std::move(next);
    }
    void remember()
    {
        this->history.push_back({this->committed, this->pending});
    }
    void commit(Ring next)
    {
        remember();
        this->pending.clear();
        (next.size() < 3 ? this->pending : this->committed) = std::move(next);
        this->current_error = Error::None;
        this->current_hover = {};
        notifyChanged();
    }
    void notifyChanged() const { if (this->changed) this->changed(); }

    std::function<void()> changed, preview_changed;
    Mode current_mode = Mode::Idle;
    Error current_error = Error::None;
    Hover current_hover;
    Drag drag = Drag::None;
    bool node_drag = false;
    std::size_t drag_index = 0;
    Point anchor;
    Ring committed, pending, before_drag;
    std::vector<Step> history;
};
}
