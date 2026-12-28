#pragma once

#include "drainage/rainfall_area_picking.h"
#include "drainage/rainfall_depth_view.h"
#include "drainage/storm_waterways.h"
#include "map/bgfx/map_bgfx_2d_projection.h"

#include <QPointF>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <unordered_map>
#include <utility>
#include <vector>

// Accepts points that keep a distance from all accepted before.
class SpacedPoints
{
public:
    explicit SpacedPoints(double distance) : distance(distance) {}

    bool add(const QPointF &point)
    {
        const std::int64_t column = std::int64_t(std::floor(point.x() / this->distance));
        const std::int64_t row = std::int64_t(std::floor(point.y() / this->distance));
        for (std::int64_t y = row - 1; y <= row + 1; ++y)
            for (std::int64_t x = column - 1; x <= column + 1; ++x)
            {
                const auto [first, last] = this->points.equal_range(key(x, y));
                for (auto other = first; other != last; ++other)
                    if (RainfallAreaPicking::distance(other->second, point) < this->distance)
                        return false;
            }
        this->points.emplace(key(column, row), point);
        return true;
    }

private:
    static std::uint64_t key(std::int64_t column, std::int64_t row)
    {
        return std::uint64_t(column) * 0x9e3779b97f4a7c15u + std::uint64_t(row);
    }

    double distance;
    std::unordered_multimap<std::uint64_t, QPointF> points;
};

// Where the waterways have their arrows. Chosen on a grid that is fixed to the
// map, once per zoom step, so that arrows stay where they are while the map
// moves and also when the waterways are read again for another part of it.
class RainfallWaterwayArrows
{
public:
    struct Arrow
    {
        RainfallArea::Point centre;
        // Along the waterway around the centre, downstream.
        RainfallArea::Point behind;
        RainfallArea::Point ahead;
        // Upstream of the centre, in km².
        double area = 0.0;
    };

    // Pixels at the zoom step; on the map 0.66 to 1.52 times as much.
    static constexpr double SquarePixels = 64.0;
    static constexpr double DistancePixels = 52.0;
    static constexpr double ReachPixels = 7.0;

    // Those with the most upstream land first. The revision is a new one
    // whenever the lines are. Where less land drains to a stream than the
    // smallest area, it has no arrows.
    const std::vector<Arrow> &follow(const std::vector<StormWaterways::Line> &lines,
                                     quint64 revision, double world_pixels, double smallest_area = 0.0)
    {
        const double zoom = std::log2(world_pixels);
        if (!std::isfinite(zoom))
            return this->arrows;
        // A little beyond the middle between two steps, so that small zoom
        // movements there do not switch back and forth.
        const bool same_step = this->valid && std::abs(zoom - this->step) <= 0.6;
        if (same_step && this->revision == revision)
            return this->arrows;
        if (!same_step)
            this->step = std::round(zoom);
        this->revision = revision;
        this->valid = true;
        this->arrows = place(lines, std::exp2(this->step), smallest_area);
        ++this->arrows_revision;
        return this->arrows;
    }
    // Another one whenever follow() has chosen again.
    quint64 arrowsRevision() const { return this->arrows_revision; }

    static std::vector<Arrow> place(const std::vector<StormWaterways::Line> &lines, double world_pixels,
                                    double smallest_area = 0.0)
    {
        struct Candidate
        {
            Arrow arrow;
            QPointF position;
        };
        // Streams grow downstream: each from where it is large enough.
        std::vector<std::vector<QPointF>> paths;
        std::vector<std::size_t> starts;
        paths.reserve(lines.size());
        starts.reserve(lines.size());
        double total = 0.0;
        for (const StormWaterways::Line &line : lines)
        {
            starts.push_back(std::size_t(std::lower_bound(line.upstream_area.cbegin(), line.upstream_area.cend(),
                                                          smallest_area) - line.upstream_area.cbegin()));
            paths.push_back(path(line, starts.back(), world_pixels));
            for (std::size_t i = 1; i < paths.back().size(); ++i)
                total += RainfallAreaPicking::distance(paths.back()[i - 1], paths.back()[i]);
        }
        // After zooming in far, the lines are still those of a large area
        // until the server has answered.
        constexpr double MaximumSquares = 20000.0;
        double square = SquarePixels;
        while (total / square > MaximumSquares)
            square *= 2.0;

        std::vector<Candidate> candidates;
        for (std::size_t i = 0; i < lines.size(); ++i)
            visitSquares(paths[i], square, [&](std::size_t piece, const QPointF &position)
            {
                Candidate candidate;
                candidate.position = position;
                candidate.arrow.centre = onMap(position, world_pixels);
                candidate.arrow.behind = onMap(along(paths[i], piece, position, -ReachPixels), world_pixels);
                candidate.arrow.ahead = onMap(along(paths[i], piece, position, ReachPixels), world_pixels);
                candidate.arrow.area = lines[i].upstream_area[starts[i] + piece];
                candidates.push_back(candidate);
            });
        // The position decides between equals, not the order of the lines,
        // which depends on where they were cut off.
        std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b)
        {
            if (a.arrow.area != b.arrow.area) return a.arrow.area > b.arrow.area;
            if (a.position.x() != b.position.x()) return a.position.x() < b.position.x();
            return a.position.y() < b.position.y();
        });
        std::vector<Arrow> chosen;
        SpacedPoints spaced(DistancePixels * square / SquarePixels);
        for (const Candidate &candidate : candidates)
            if (spaced.add(candidate.position))
                chosen.push_back(candidate.arrow);
        return chosen;
    }

private:
    // In pixels of the whole world, without a jump at the date line.
    static std::vector<QPointF> path(const StormWaterways::Line &line, std::size_t start, double world_pixels)
    {
        std::vector<QPointF> points;
        points.reserve(line.points.size() - start);
        double previous = 0.0;
        for (std::size_t i = start; i < line.points.size(); ++i)
        {
            const RainfallArea::Point &point = line.points[i];
            const MapBgfx2d::WorldPoint world = MapBgfx2d::worldFromWgs84(point.longitude, point.latitude);
            const double x = points.empty() ? world.x : MapBgfx2d::wrapNearest(world.x, previous);
            previous = x;
            points.push_back(QPointF(x, world.y) * world_pixels);
        }
        return points;
    }

    static RainfallArea::Point onMap(const QPointF &position, double world_pixels)
    {
        return {position.x() / world_pixels * 360.0 - 180.0, Rainfall::latitudeAtY(position.y() / world_pixels)};
    }

    // Calls visit(piece, point) once per square that the path crosses, with
    // its point nearest to the middle of the square.
    template <typename Visit>
    static void visitSquares(const std::vector<QPointF> &path, double square, Visit visit)
    {
        struct Nearest
        {
            double distance = std::numeric_limits<double>::infinity();
            std::size_t piece = 0;
            QPointF point;
        };
        std::map<std::pair<std::int64_t, std::int64_t>, Nearest> squares;
        std::vector<double> cuts;
        for (std::size_t i = 0; i + 1 < path.size(); ++i)
        {
            const QPointF from = path[i], delta = path[i + 1] - from;
            const double squared = QPointF::dotProduct(delta, delta);
            if (!(squared > 0.0) || !std::isfinite(squared))
                continue;
            cuts.assign({0.0, 1.0});
            const auto cut = [&](double start, double length)
            {
                if (length == 0.0) return;
                const double low = std::min(start, start + length), high = std::max(start, start + length);
                for (double edge = std::floor(low / square) + 1.0; edge * square < high; edge += 1.0)
                    cuts.push_back(std::clamp((edge * square - start) / length, 0.0, 1.0));
            };
            cut(from.x(), delta.x());
            cut(from.y(), delta.y());
            std::sort(cuts.begin(), cuts.end());
            for (std::size_t j = 0; j + 1 < cuts.size(); ++j)
            {
                if (!(cuts[j] < cuts[j + 1])) continue;
                const QPointF inside = from + delta * ((cuts[j] + cuts[j + 1]) * 0.5);
                const std::pair<std::int64_t, std::int64_t> index(std::int64_t(std::floor(inside.x() / square)),
                                                                  std::int64_t(std::floor(inside.y() / square)));
                const QPointF middle((double(index.first) + 0.5) * square, (double(index.second) + 0.5) * square);
                const double t = std::clamp(QPointF::dotProduct(middle - from, delta) / squared, cuts[j], cuts[j + 1]);
                const QPointF point = from + delta * t;
                const double distance = RainfallAreaPicking::distance(point, middle);
                Nearest &nearest = squares[index];
                if (distance < nearest.distance)
                    nearest = {distance, i, point};
            }
        }
        for (const auto &[index, nearest] : squares)
            visit(nearest.piece, nearest.point);
    }

    // The point that far along the path, or its end.
    static QPointF along(const std::vector<QPointF> &path, std::size_t piece, QPointF position, double distance)
    {
        const bool forward = distance > 0.0;
        double left = std::abs(distance);
        for (std::size_t i = forward ? piece + 1 : piece;; forward ? ++i : --i)
        {
            const double length = RainfallAreaPicking::distance(position, path[i]);
            if (length >= left)
                return position + (path[i] - position) * (left / length);
            left -= length;
            position = path[i];
            if (i == (forward ? path.size() - 1 : 0))
                return position;
        }
    }

    std::vector<Arrow> arrows;
    double step = 0.0;
    quint64 revision = 0;
    quint64 arrows_revision = 0;
    bool valid = false;
};
