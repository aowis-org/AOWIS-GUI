#pragma once

#include "drainage/rainfall_area_selection.h"
#include "drainage/rainfall_parameters.h"
#include <numbers>

namespace Rainfall
{
struct TerrainBounds
{
    double west, south, east, north;
};

// Call for a validated nonempty ring and parameters. The rainfall mask remains
// the exact polygon. The domain allows a modest amount of dry terrain around it
// (10% of each span per side, at least two nominal cells). A clipped domain
// boundary remains an open outlet, not a physical catchment boundary.
inline TerrainBounds terrainBounds(const RainfallArea::Ring &ring, const Parameters &p)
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
                                      2.0 * p.resolution_m / metres_per_degree);
    const double lon_margin = std::max((b.east - b.west) * 0.1,
                                      2.0 * p.resolution_m / (metres_per_degree * std::cos(latitude)));
    return {std::max(-180.0, b.west - lon_margin), std::max(-85.0, b.south - lat_margin),
            std::min(180.0, b.east + lon_margin), std::min(85.0, b.north + lat_margin)};
}
} // namespace Rainfall
