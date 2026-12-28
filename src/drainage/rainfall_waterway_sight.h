#pragma once

#include "drainage/rainfall_waterway_arrows.h"
#include "geo/geo_wgs84_ellipsoid.h"
#include "map/bgfx/map_bgfx_globe_icon_index.h"

#include <cmath>
#include <cstddef>
#include <vector>

// Which arrows of the waterways can be on the screen of the globe. They are
// placed for a wider area than that, and every one that is drawn needs the
// height of the terrain below it, which takes far longer than this.
class RainfallWaterwaySight
{
public:
    using Frustum = MapBgfxGlobeIconIndex::Frustum;

    // For every frame. The revision is a new one whenever the arrows are.
    void look(const std::vector<RainfallWaterwayArrows::Arrow> &arrows, quint64 arrows_revision,
              const Frustum &frustum)
    {
        if (!this->valid || this->arrows_revision != arrows_revision)
        {
            this->arrows.clear();
            for (const RainfallWaterwayArrows::Arrow &arrow : arrows)
                this->arrows.push_back(anchorOf(arrow.centre));
            this->arrows_revision = arrows_revision;
        }
        this->valid = true;
        this->arrows_needed.assign(this->arrows.size(), false);
        for (std::size_t i = 0; i < this->arrows.size(); ++i)
            this->arrows_needed[i] = frustum.beyond(this->arrows[i].ground, this->arrows[i].up) == 0;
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
    quint64 arrows_revision = 0;
    std::vector<Anchor> arrows;
    std::vector<bool> arrows_needed;
};
