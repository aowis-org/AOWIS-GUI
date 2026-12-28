#pragma once

#include "map/bgfx/map_bgfx_hud.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"
#include "map/bgfx/map_bgfx_hud_text_cache.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QPointF>
#include <QSizeF>
#include <QString>

#include <algorithm>
#include <cmath>

// How to set the marker of the Drainage Monitor, told in the Storm Inspector
// and, until the first marker is set, on the map.
namespace DrainageMarkerHint
{
inline QString setText()
{
    return QCoreApplication::translate("DrainageMarkerHint",
        "Right-click the map to see a point's values and its drainage basin.");
}

inline QString moveText()
{
    return QCoreApplication::translate("DrainageMarkerHint", "Right-click elsewhere to move the marker.");
}

// Bottom centre, looks like the HUD's hint for a camera gesture and leaves
// room for that below it. Only informs: it takes no clicks.
// The canvas is drawn with the offset, which is one of whole device pixels.
inline void draw(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache, const QSizeF &viewport, const QPointF &offset,
                 const QFont &font, const MapBgfxHud::Palette &palette)
{
    constexpr double Margin = 12.0;
    constexpr double Padding = 6.0;
    constexpr double Radius = 4.0;
    constexpr double Gap = 4.0;
    const double available = viewport.width() - 2.0 * (Margin + Padding);
    if (available < 1.0)
        return;
    const QString text = QFontMetricsF(font).elidedText(setText(), Qt::ElideRight, std::floor(available));
    const QSizeF size = cache->measure(text, font);
    const double width = std::ceil(size.width() + 2.0 * Padding);
    const double height = std::ceil(size.height() + 2.0 * Padding);
    const MapBgfxHudRect box{std::floor((viewport.width() - width) * 0.5) - offset.x(),
                             std::floor(viewport.height() - Margin - Gap - 2.0 * height) - offset.y(), width, height};
    canvas->fillRoundedRect(box, Radius, palette.panel);
    canvas->strokeRoundedRect(box, Radius, 1.0, palette.border);
    // On whole device pixels, otherwise the text is blurred.
    const double ratio = cache->devicePixelRatio();
    const auto snap = [ratio](double value) { return std::round(value * ratio) / ratio; };
    canvas->sprite(snap(box.x + Padding), snap(box.y + Padding), cache->text(text, font), palette.text);
}
}
