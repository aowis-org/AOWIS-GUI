#pragma once

#include "drainage/rainfall_heatmap.h"
#include "map/bgfx/map_bgfx_hud.h"

#include <optional>

// The map legend of the drainage modes. It fills the same MapBgfxHud legend as
// the Distribution Monitor (map_bgfx_legend_content.h): a drop-down for the
// quantity, its colour ramp with the palette menu (flip and reset included)
// and, for depths on a native DEM mesh, a drop-down for the display mode.
namespace Rainfall
{
// MapBgfxHud::Command::group of the legend's drop-downs.
inline constexpr int LegendQuantityGroup = 0;
inline constexpr int LegendDisplayModeGroup = 1;
// MapBgfxHud::Command::value of the quantity "None"; any other value of
// that group is a RasterMetric.
inline constexpr int LegendNoQuantity = -1;

struct LegendState
{
    enum class Download
    {
        Idle,
        // The server calculates the quantity first.
        Preparing,
        Running,
        Failed
    };

    // Empty: the heatmap is switched off ("None").
    std::optional<RasterMetric> quantity;
    HeatmapStyle style;
    // The downloaded raster of quantity, or null while there is none.
    const DepthRaster *raster = nullptr;
    Download download = Download::Idle;
    int download_percent = 0;
    // The model outcome has a standing-water depth raster.
    bool depth_available = true;
    // The server can calculate volume and speed.
    bool flow_available = false;
    // Results belong to DEM nodes instead of raster cells.
    bool per_node = false;
};

MapBgfxHud::Legend legendContent(const LegendState &state);
} // namespace Rainfall
