#pragma once

#include "drainage/rainfall_area_selection.h"
#include <numbers>

namespace Rainfall
{
struct TerrainBounds
{
    double west, south, east, north;
};

// Call for a validated nonempty ring. The rainfall mask remains
// the exact polygon. The domain allows a modest amount of dry terrain around it
// (10% of each span per side, at least 60 m). This is only padding; the
// server independently discovers and aligns the native grid. A clipped domain
// boundary remains an open outlet, not a physical catchment boundary.
inline TerrainBounds terrainBounds(const RainfallArea::Ring &ring)
{
    TerrainBounds b{180.0, 85.0, -180.0, -85.0};
    for (const auto point : ring) {
        b.west = std::min(b.west, point.longitude);
        b.east = std::max(b.east, point.longitude);
        b.south = std::min(b.south, point.latitude);
        b.north = std::max(b.north, point.latitude);
    }
    constexpr double metres_per_degree = 111195.08;
    const double latitude = (b.south + b.north) * 0.5 * std::numbers::pi / 180.0;
    const double lat_margin = std::max((b.north - b.south) * 0.1,
                                      60.0 / metres_per_degree);
    const double lon_margin = std::max((b.east - b.west) * 0.1,
                                      60.0 / (metres_per_degree * std::cos(latitude)));
    return {std::max(-180.0, b.west - lon_margin), std::max(-85.0, b.south - lat_margin),
            std::min(180.0, b.east + lon_margin), std::min(85.0, b.north + lat_margin)};
}
} // namespace Rainfall
