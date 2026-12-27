#include "drainage/rainfall_legend_content.h"

#include "map/bgfx/map_bgfx_legend_palettes.h"

#include <QStringList>

namespace
{
using Rainfall::DepthDisplayMode;
using Rainfall::DepthRaster;
using Rainfall::HeatmapStyle;
using Rainfall::LegendState;
using Rainfall::RasterMetric;

QString heatmapScope()
{
    return QCoreApplication::translate("MapBgfxLegendContent", "Heatmap");
}

QString downloadSuffix(const LegendState &state)
{
    switch (state.download)
    {
    case LegendState::Download::Running:
        return QStringLiteral(" · %1 %").arg(state.download_percent);
    case LegendState::Download::Failed:
        return QStringLiteral(" · ")
            + QCoreApplication::translate("RainfallDepthOverlay", "Download failed");
    case LegendState::Download::Idle:
        break;
    }
    return QString();
}

void fillQuantities(const LegendState &state, MapBgfxHud::LegendGroup *group)
{
    group->items.append(MapBgfxLegendPalettes::groupTitle(
        heatmapScope(), QCoreApplication::translate("LiveUiText", "None"), QString()));
    group->values.append(Rainfall::LegendNoQuantity);
    for (const RasterMetric metric : Rainfall::HeatmapQuantities)
    {
        if (metric == RasterMetric::StandingDepth && !state.depth_available)
            continue;
        QString title = MapBgfxLegendPalettes::groupTitle(
            heatmapScope(), Rainfall::quantityName(metric),
            Rainfall::quantityUnit(metric, state.per_node));
        if (state.quantity == metric)
        {
            group->current = int(group->items.size());
            title += downloadSuffix(state);
        }
        group->items.append(title);
        group->values.append(static_cast<int>(metric));
    }
}

// How the shown colours relate to the simulation's samples.
QString samplingNote(const DepthRaster &raster, const HeatmapStyle &style)
{
    const bool area = style.metric == RasterMetric::ContributingArea;
    if (!(raster.maximum() > 0))
        return style.metric == RasterMetric::StandingDepth
            ? QCoreApplication::translate("RainfallDepthOverlay", "No standing water")
            : QCoreApplication::translate("RainfallDepthOverlay", "No positive values");
    if (raster.hasNativeNodeDepths())
        return style.mode == DepthDisplayMode::Smooth
            ? QCoreApplication::translate("RainfallDepthOverlay", "Smooth display; overview maxima")
            : QCoreApplication::translate("RainfallDepthOverlay", "Triangle depth; overview maxima");
    if (raster.cornerMaximumDisplay())
        return area
            ? QCoreApplication::translate("RainfallDepthOverlay", "Max corner value; log scale")
            : QCoreApplication::translate("RainfallDepthOverlay", "Max corner value per quad");
    return area
        ? QCoreApplication::translate("RainfallDepthOverlay", "Log scale; maxima at this zoom")
        : QCoreApplication::translate("RainfallDepthOverlay", "Zero cells transparent");
}

QString rampNote(const DepthRaster &raster, const HeatmapStyle &style)
{
    QStringList lines{samplingNote(raster, style)};
    if (style.metric == RasterMetric::GeneratedRunoff)
        lines.append(QCoreApplication::translate(
            "RainfallDepthOverlay", "Local event-total volume, not discharge"));
    else if (style.metric == RasterMetric::ContributingArea)
        lines.append(QCoreApplication::translate(
            "RainfallDepthOverlay", "Terrain-derived, independent of rainfall"));
    return lines.join(QLatin1Char('\n'));
}

void fillRamp(const LegendState &state, MapBgfxHud::LegendRamp *ramp)
{
    ramp->visible = true;
    ramp->minimum = 0.0;
    ramp->maximum = state.raster->maximum();
    ramp->unit = Rainfall::quantityUnit(state.style.metric, state.per_node);
    ramp->logarithmic = state.style.metric == RasterMetric::ContributingArea;
    ramp->note = rampNote(*state.raster, state.style);
    MapBgfxLegendPalettes::setPalette(ramp, state.style.palette, state.style.palette_flipped,
                                      NetworkSymbologyDefaultHeatmapPalette);
}

void fillDisplayModes(const HeatmapStyle &style, MapBgfxHud::LegendGroup *group)
{
    const QString scope = QCoreApplication::translate("RainfallDepthOverlay", "Depth display");
    group->items.append(MapBgfxLegendPalettes::groupTitle(
        scope, QCoreApplication::translate("RainfallDepthOverlay", "Engineering"), QString()));
    group->values.append(static_cast<int>(DepthDisplayMode::Engineering));
    group->items.append(MapBgfxLegendPalettes::groupTitle(
        scope, QCoreApplication::translate("RainfallDepthOverlay", "Smooth (visual only)"), QString()));
    group->values.append(static_cast<int>(DepthDisplayMode::Smooth));
    group->current = style.mode == DepthDisplayMode::Smooth ? 1 : 0;
}
}

MapBgfxHud::Legend Rainfall::legendContent(const LegendState &state)
{
    MapBgfxHud::Legend legend;
    legend.visible = true;
    MapBgfxHud::LegendGroup &quantity = legend.groups[std::size_t(LegendQuantityGroup)];
    fillQuantities(state, &quantity);
    if (state.quantity && state.raster != nullptr)
    {
        fillRamp(state, &quantity.ramp);
        if (state.raster->hasNativeNodeDepths())
            fillDisplayModes(state.style, &legend.groups[std::size_t(LegendDisplayModeGroup)]);
    }
    MapBgfxLegendPalettes::appendChoices(&legend);
    return legend;
}
