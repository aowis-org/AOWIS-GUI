#pragma once

#include "drainage/storm_waterways.h"
#include "map/bgfx/map_bgfx_terrain_lines.h"

#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

// The lines of the waterways. The graphics card draws them, so this only runs
// when other waterways have been read.
class RainfallWaterwayLines
{
public:
    static constexpr quint32 Blue = 0xff0a4fa8;

    // Of an arrow, and what the width of a line refers to. Grows with every
    // tenfold area, so that rivers stand out from brooks. The usual area is
    // that of the smallest streams shown with the usual detail.
    static double arrowLength(double area, double usual_area)
    {
        const double decades = area > 0.0 && usual_area > 0.0 ? std::log10(area / usual_area) : 0.0;
        return std::clamp(10.0 + 3.0 * decades, 10.0, 19.0);
    }

    // Of a line. Below 1 for streams that only more detail shows. They are many
    // and must not cover the map, so they also have no edge.
    static double thinness(double area, double usual_area)
    {
        return area > 0.0 && area < usual_area ? std::max(0.4, std::pow(area / usual_area, 0.3)) : 1.0;
    }

    // The revision is a new one whenever the waterways are.
    const std::shared_ptr<const MapBgfxTerrainLines> &follow(const std::vector<StormWaterways::Line> &waterways,
                                                             quint64 revision, double usual_area)
    {
        if (!this->lines || this->revision != revision)
        {
            this->lines = std::make_shared<const MapBgfxTerrainLines>(linesOf(waterways, usual_area));
            this->revision = revision;
        }
        return this->lines;
    }

    static MapBgfxTerrainLines linesOf(const std::vector<StormWaterways::Line> &waterways, double usual_area)
    {
        MapBgfxTerrainLines lines;
        std::vector<MapBgfxTerrainLines::Point> points;
        for (const StormWaterways::Line &waterway : waterways)
        {
            points.clear();
            points.reserve(waterway.points.size());
            for (std::size_t i = 0; i < waterway.points.size(); ++i)
            {
                const double area = waterway.upstream_area[i];
                points.push_back({waterway.points[i].longitude, waterway.points[i].latitude,
                                  float(0.16 * arrowLength(area, usual_area) * thinness(area, usual_area)),
                                  !(area < usual_area)});
            }
            lines.add(points);
        }
        return lines;
    }

    static MapBgfxTerrainLineStyle style(double width_scale)
    {
        return {width_scale, Blue, 1.4, 0x90ffffff};
    }

private:
    std::shared_ptr<const MapBgfxTerrainLines> lines;
    quint64 revision = 0;
};
