#pragma once

#include "drainage/rainfall_depth_raster.h"
#include "network/network_symbology.h"

#include <QCoreApplication>
#include <QString>

#include <array>

// What the drainage heatmap shows and how it is coloured. One value
// shared by the 2D overlay, the globe tiles and the HUD legend, so that the
// three can never disagree about the quantity or its colours.
namespace Rainfall
{
struct HeatmapStyle
{
    RasterMetric metric = RasterMetric::StandingDepth;
    DepthDisplayMode mode = DepthDisplayMode::Engineering;
    NetworkSymbologyPalette palette = NetworkSymbologyDefaultHeatmapPalette;
    bool palette_flipped = false;
    int opacity_percent = 75;
};

// The quantities offered as a heatmap, in menu order; the first one is shown
// by default. The remaining raster products (downstream links, elevations)
// only serve arrows and inspection.
inline constexpr std::array<RasterMetric, 5> HeatmapQuantities = {{
    RasterMetric::ContributingArea,
    RasterMetric::StormVolume,
    RasterMetric::FlowSpeed,
    RasterMetric::StandingDepth,
    RasterMetric::GeneratedRunoff
}};

inline QString quantityName(RasterMetric metric)
{
    switch (metric)
    {
    case RasterMetric::GeneratedRunoff:
        return QCoreApplication::translate("RainfallDepthOverlay", "Generated runoff");
    case RasterMetric::ContributingArea:
        return QCoreApplication::translate("RainfallDepthOverlay", "Contributing area");
    case RasterMetric::StormVolume:
        return QCoreApplication::translate("RainfallDepthOverlay", "Storm water volume");
    case RasterMetric::FlowSpeed:
        return QCoreApplication::translate("RainfallDepthOverlay", "Flow speed");
    default:
        return QCoreApplication::translate("RainfallDepthOverlay", "Standing-water depth");
    }
}

// Runoff is a volume per DEM node or, for older results, per raster cell.
inline QString quantityUnit(RasterMetric metric, bool per_node)
{
    switch (metric)
    {
    case RasterMetric::GeneratedRunoff:
        return per_node ? QCoreApplication::translate("RainfallDepthOverlay", "m³/node")
                        : QCoreApplication::translate("RainfallDepthOverlay", "m³/cell");
    case RasterMetric::ContributingArea:
        return QStringLiteral("m²");
    case RasterMetric::StormVolume:
        return QStringLiteral("m³");
    case RasterMetric::FlowSpeed:
        return QStringLiteral("m/s");
    default:
        return QStringLiteral("m");
    }
}

inline QString quantityTitle(RasterMetric metric, bool per_node)
{
    return QStringLiteral("%1 [%2]").arg(quantityName(metric), quantityUnit(metric, per_node));
}
} // namespace Rainfall
