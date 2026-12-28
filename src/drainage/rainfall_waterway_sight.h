#pragma once

#include "drainage/rainfall_waterway_arrows.h"
#include "drainage/storm_waterways.h"
#include "geo/geo_wgs84_ellipsoid.h"
#include "map/bgfx/map_bgfx_globe_icon_index.h"

#include <cmath>
#include <cstddef>
#include <vector>

// Which parts of the waterways can be on the screen of the globe. They are
// read for a wider area than that, and every point that is drawn needs the
// height of the terrain below it, which takes far longer than this.
class RainfallWaterwaySight
{
public:
    using Frustum = MapBgfxGlobeIconIndex::Frustum;

    // For every frame. The revisions are new ones whenever the lines or the
    // arrows are.
    void look(const std::vector<StormWaterways::Line> &lines, quint64 lines_revision,
              const std::vector<RainfallWaterwayArrows::Arrow> &arrows, quint64 arrows_revision,
              const Frustum &frustum)
    {
        if (!this->valid || this->lines_revision != lines_revision)
        {
            this->first_points.clear();
            this->points.clear();
            for (const StormWaterways::Line &line : lines)
            {
                this->first_points.push_back(this->points.size());
                for (const RainfallArea::Point &point : line.points)
                    this->points.push_back(anchorOf(point));
            }
            this->first_points.push_back(this->points.size());
            this->lines_revision = lines_revision;
        }
        if (!this->valid || this->arrows_revision != arrows_revision)
        {
            this->arrows.clear();
            for (const RainfallWaterwayArrows::Arrow &arrow : arrows)
                this->arrows.push_back(anchorOf(arrow.centre));
            this->arrows_revision = arrows_revision;
        }
        this->valid = true;

        this->points_needed.assign(this->points.size(), false);
        for (std::size_t line = 0; line + 1 < this->first_points.size(); ++line)
        {
            unsigned previous = 0;
            for (std::size_t i = this->first_points[line]; i < this->first_points[line + 1]; ++i)
            {
                const unsigned beyond = frustum.beyond(this->points[i].ground, this->points[i].up);
                // Long pieces can cross the screen between two hidden points.
                if (i > this->first_points[line] && (beyond & previous) == 0)
                    this->points_needed[i - 1] = this->points_needed[i] = true;
                previous = beyond;
            }
        }
        this->arrows_needed.assign(this->arrows.size(), false);
        for (std::size_t i = 0; i < this->arrows.size(); ++i)
            this->arrows_needed[i] = frustum.beyond(this->arrows[i].ground, this->arrows[i].up) == 0;
    }

    bool needsPoint(std::size_t line, std::size_t point) const
    {
        return this->points_needed[this->first_points[line] + point];
    }
    bool needsArrow(std::size_t arrow) const { return this->arrows_needed[arrow]; }

private:
    struct Anchor
    {
        MapBgfxGlobeIconIndex::Position ground;
        MapBgfxGlobeIconIndex::Position up;
    };

    static Anchor anchorOf(const RainfallArea::Point &point)
    {
        constexpr double RadiansPerDegree = 3.14159265358979323846 / 180.0;
        const double longitude = point.longitude * RadiansPerDegree;
        const double latitude = point.latitude * RadiansPerDegree;
        const GeoWgs84Ellipsoid::EcefPositionD ground =
            GeoWgs84Ellipsoid::geodeticToEcefD(point.longitude, point.latitude, 0.0);
        return {{ground.x, ground.y, ground.z},
                {std::cos(latitude) * std::cos(longitude), std::cos(latitude) * std::sin(longitude),
                 std::sin(latitude)}};
    }

    bool valid = false;
    quint64 lines_revision = 0;
    quint64 arrows_revision = 0;
    // Of all lines, one after the other.
    std::vector<Anchor> points;
    // Where each line begins in points, and the end of the last one.
    std::vector<std::size_t> first_points;
    std::vector<Anchor> arrows;
    std::vector<bool> points_needed;
    std::vector<bool> arrows_needed;
};
