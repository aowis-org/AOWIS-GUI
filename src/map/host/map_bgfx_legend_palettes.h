#ifndef MAP_BGFX_LEGEND_PALETTES_H
#define MAP_BGFX_LEGEND_PALETTES_H

#include "map/bgfx/map_bgfx_hud.h"
#include "network/network_symbology_rendering.h"

#include <array>

// Titles, colour ramps and palette menu shared by every HUD legend
// (Distribution Monitor and the drainage modes).
namespace MapBgfxLegendPalettes
{
// Palette menu order: sequential first, then diverging.
inline constexpr std::array<NetworkSymbologyPalette, NetworkSymbologyPaletteCount> Choices = {{
    NetworkSymbologyPalette::Viridis,
    NetworkSymbologyPalette::Cividis,
    NetworkSymbologyPalette::Plasma,
    NetworkSymbologyPalette::Inferno,
    NetworkSymbologyPalette::Magma,
    NetworkSymbologyPalette::Batlow,
    NetworkSymbologyPalette::Turbo,
    NetworkSymbologyPalette::CoolWarm,
    NetworkSymbologyPalette::RedBlue
}};

inline QString groupTitle(const QString &scope, const QString &metric, const QString &unit)
{
    if (unit.isEmpty())
        return QStringLiteral("%1 · %2").arg(scope, metric);
    return QStringLiteral("%1 · %2 [%3]").arg(scope, metric, unit);
}

inline bool isDiverging(NetworkSymbologyPalette palette)
{
    return palette == NetworkSymbologyPalette::CoolWarm
        || palette == NetworkSymbologyPalette::RedBlue;
}

// The palette's stops in ramp order; flipped reverses them, which is what
// networkSymbologyInterpolatedRampColor(1 - fraction) does per sample.
inline QVector<QRgb> stops(NetworkSymbologyPalette palette, bool flipped)
{
    const std::array<QColor, NetworkSymbologyRampColorCount> &colors =
        networkSymbologyPaletteColors(palette);
    QVector<QRgb> result;
    result.reserve(qsizetype(colors.size()));
    for (std::size_t index = 0; index < colors.size(); ++index)
    {
        const std::size_t source = flipped ? colors.size() - 1 - index : index;
        result.append(colors.at(source).rgb());
    }
    return result;
}

inline void setPalette(MapBgfxHud::LegendRamp *ramp, NetworkSymbologyPalette palette, bool flipped,
                       NetworkSymbologyPalette default_palette)
{
    ramp->colors = stops(palette, flipped);
    ramp->palette = static_cast<int>(palette);
    ramp->flipped = flipped;
    ramp->default_palette = static_cast<int>(default_palette);
    ramp->default_flipped = false;
}

inline void appendChoices(MapBgfxHud::Legend *legend)
{
    for (const NetworkSymbologyPalette palette : Choices)
    {
        MapBgfxHud::LegendPaletteChoice choice;
        choice.value = static_cast<int>(palette);
        choice.name = networkSymbologyPaletteName(palette);
        choice.colors = stops(palette, false);
        choice.diverging = isDiverging(palette);
        legend->palettes.append(choice);
    }
}
}

#endif // MAP_BGFX_LEGEND_PALETTES_H
