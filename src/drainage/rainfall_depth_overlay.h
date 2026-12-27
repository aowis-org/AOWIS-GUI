#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_depth_tile.h"
#include <QImage>
#include "map/bgfx/map_bgfx_2d_projection.h"
#include "map/bgfx/map_bgfx_hud.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"
#include "map/bgfx/map_bgfx_hud_text_cache.h"
#include "network/network_symbology_rendering.h"
#include <QApplication>
#include <QCoreApplication>
#include <QFontMetricsF>
#include <QPalette>
#include <array>

namespace RainfallDepthOverlay
{
// Clip a linearly interpolated triangle to each existing palette interval.
// The HUD already interpolates vertex colours, so separating the ramp
// intervals gives the same scalar-to-colour mapping as the globe texture.
// An entirely dry triangle is never submitted.
struct DepthVertex {
    MapBgfxHudPoint point;
    double fraction;
};
inline QVector<DepthVertex> clipDepth(const QVector<DepthVertex> &polygon,
                                       double limit, bool above)
{
    QVector<DepthVertex> out;
    if (polygon.isEmpty()) return out;
    auto a=polygon.back();
    auto inside=[&](double v){return above ? v>=limit : v<=limit;};
    for (const auto &b:polygon) {
        if (inside(a.fraction)!=inside(b.fraction)) {
            const double t=(limit-a.fraction)/(b.fraction-a.fraction);
            out.append(DepthVertex{{std::lerp(a.point.x,b.point.x,t),
                                    std::lerp(a.point.y,b.point.y,t)},limit});
        }
        if (inside(b.fraction)) out.append(b);
        a=b;
    }
    return out;
}

inline void drawDepthTriangle(MapBgfxHudCanvas *canvas, const QVector<DepthVertex> &triangle,
                              NetworkSymbologyPalette palette, bool flipped, quint32 alpha)
{
    const double low=std::min({triangle[0].fraction,triangle[1].fraction,triangle[2].fraction});
    const double high=std::max({triangle[0].fraction,triangle[1].fraction,triangle[2].fraction});
    if (high<=0) return;
    const auto emitPolygon=[&](const QVector<DepthVertex> &polygon) {
        if (polygon.size()<3) return;
        QVector<MapBgfxHudPoint> points;
        QVector<quint32> colors;
        for (const auto &v:polygon) {
            points.append(v.point);
            colors.append(alpha | (networkSymbologyInterpolatedRampColor(v.fraction,palette,flipped).rgb() & 0x00ffffffu));
        }
        canvas->fillConvexPolygonArgb(points,colors);
    };
    if (low==high) {
        emitPolygon(triangle);
        return;
    }
    const int intervals=int(networkSymbologyPaletteColors(palette).size())-1;
    for (int i=0;i<intervals;++i) {
        const double a=double(i)/intervals,b=double(i+1)/intervals;
        if (b<=low || a>=high) continue;
        emitPolygon(clipDepth(clipDepth(triangle,a,true),b,false));
    }
}

inline std::size_t draw(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                        const Rainfall::DepthRaster &raster, const MapBgfx2d::Camera &camera,
                        const QSizeF &viewport, NetworkSymbologyPalette palette, bool flipped, int opacity,
                        Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth)
{
    const Rainfall::DepthView view{camera.center.x, camera.center.y, camera.world_pixels,
                                   viewport.width(), viewport.height()};
    const auto visible = Rainfall::visibleDepth(raster, view);
    if (!raster.sealed() || raster.maximum() <= 0 || opacity <= 0) return visible.level;
    const auto &level = raster.levels()[visible.level];
    canvas->setWhiteTexel(cache->whiteU(), cache->whiteV());
    const quint32 alpha = quint32(std::clamp(opacity, 0, 100)*255/100) << 24;
    if (visible.level==0 && Rainfall::detailAtScale(raster,view.world_pixels)) {
        const auto &g=raster.geometry();
        const double maximum=raster.maximum();
        for (int y=visible.y0;y<visible.y1;++y) {
            const double top=Rainfall::screenY(view,g.north-y*g.step_lat);
            const double bottom=Rainfall::screenY(view,g.north-(y+1)*g.step_lat);
            for (int x=visible.x0;x<visible.x1;++x) {
                if (level.at(x,y)<=0) continue;
                // Unclipped vertex positions preserve interpolation when a
                // native quad is only partially visible on screen.
                const double left=visible.left+x*visible.dx, right=left+visible.dx;
                const auto [nw,ne,sw,se]=raster.nativeCorners(x,y);
                const DepthVertex a{{left,top},nw/maximum}, b{{right,top},ne/maximum},
                                  c{{left,bottom},sw/maximum}, d{{right,bottom},se/maximum};
                drawDepthTriangle(canvas,{a,c,b},palette,flipped,alpha);
                drawDepthTriangle(canvas,{b,c,d},palette,flipped,alpha);
            }
        }
        return visible.level;
    }
    std::array<quint32, 256> colors;
    for (std::size_t i = 0; i < colors.size(); ++i)
        colors[i] = alpha | (networkSymbologyInterpolatedRampColor(double(i)/255, palette, flipped).rgb() & 0x00ffffffu);
    for (int y = visible.y0; y < visible.y1; ++y) {
        for (int x = visible.x0; x < visible.x1; ++x) {
            const float depth = level.at(x,y);
            if (!(depth > 0)) continue; // dry source cells are transparent
            const auto rect = Rainfall::cellRect(raster.geometry(), view, visible, level.stride, x, y);
            const int bucket = std::clamp(int(std::lround(255.0 * Rainfall::normalizedRasterValue(metric, depth, raster.maximum()))), 0, 255);
            canvas->fillRect({rect.left, rect.top, rect.right-rect.left, rect.bottom-rect.top}, colors[bucket]);
        }
    }
    return visible.level;
}

inline QImage tileImage(const Rainfall::DepthRaster &raster, int zoom, int x, int y,
                        NetworkSymbologyPalette palette, bool flipped,
                        Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth)
{
    const auto values = Rainfall::depthTile(raster, zoom, x, y);
    if (values.empty()) return {};
    constexpr int size = Rainfall::DepthTileSize;
    QImage image(size, size, QImage::Format_RGBA8888_Premultiplied);
    if (image.isNull()) return {};
    std::array<QColor, 256> colors;
    for (std::size_t i = 0; i < colors.size(); ++i)
        colors[i] = networkSymbologyInterpolatedRampColor(double(i)/255, palette, flipped);
    for (int row = 0; row < size; ++row) {
        auto *pixel = image.scanLine(row);
        for (int col = 0; col < size; ++col, pixel += 4) {
            const float value = values[std::size_t(row)*size+col];
            if (value > 0) {
                const auto &color = colors[std::clamp(int(std::lround(255.0*Rainfall::normalizedRasterValue(metric, value, raster.maximum()))), 0, 255)];
                pixel[0] = color.red(); pixel[1] = color.green(); pixel[2] = color.blue(); pixel[3] = 255;
            } else {
                pixel[0] = pixel[1] = pixel[2] = pixel[3] = 0;
            }
        }
    }
    return image;
}

inline QString text(const char *source)
{
    return QCoreApplication::translate("RainfallDepthOverlay", source);
}

// Use the same bgfx HUD primitives, formatting and palettes as the Distribution
// legend, without exposing irrelevant node/link controls in Drainage.
inline void legend(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                   const Rainfall::DepthRaster &raster, const QSizeF &viewport,
                   NetworkSymbologyPalette palette, bool flipped, std::size_t level, bool globe = false,
                   Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth)
{
    const double width = std::min(260.0, viewport.width()-24.0);
    if (width < 125 || viewport.height() < 100) return;
    const QFont font = QApplication::font();
    const QPalette theme = QApplication::palette();
    using Metric = Rainfall::RasterMetric;
    const QString quantity = metric == Metric::GeneratedRunoff
        ? (raster.cornerMaximumDisplay()
            ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Generated runoff [m³/node]"))
            : text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Generated runoff [m³/cell]")))
        : metric == Metric::ContributingArea
            ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Contributing area [m²]"))
            : text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Standing-water depth [m]"));
    const QString title = QFontMetricsF(font).elidedText(quantity, Qt::ElideRight, width-16);
    const QString lower = QStringLiteral("0");
    const QString upper = MapBgfxHud::formatLegendValue(raster.maximum());
    const QString midpoint = MapBgfxHud::formatLegendValue(Rainfall::rasterMidpoint(metric, raster.maximum()));
    const QString note = QFontMetricsF(font).elidedText(
        raster.maximum() == 0 ? (metric == Metric::StandingDepth
            ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "No standing water"))
            : text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "No positive values")))
            : raster.hasNativeNodeDepths()
                ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Triangle depth; overview maxima"))
            : raster.cornerMaximumDisplay()
                ? (metric == Metric::ContributingArea
                    ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Max corner value; log scale"))
                    : text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Max corner value per quad")))
            : metric == Metric::ContributingArea
                ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Log scale; maxima at this zoom"))
            : globe ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Max value per map texel"))
            : level > 0 ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Block maxima at this zoom"))
                        : text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Zero cells transparent")),
        Qt::ElideRight, width-16);
    cache->beginFrame();
    auto title_sprite = cache->text(title, font);
    auto lower_sprite = cache->text(lower, font);
    auto upper_sprite = cache->text(upper, font);
    auto note_sprite = cache->text(note, font);
    auto mid_sprite = cache->text(midpoint, font);
    if (cache->evictedSinceFrameStart()) {
        // A reset may invalidate sprites acquired before it.
        cache->beginFrame();
        title_sprite = cache->text(title, font);
        lower_sprite = cache->text(lower, font);
        upper_sprite = cache->text(upper, font);
        note_sprite = cache->text(note, font);
        mid_sprite = cache->text(midpoint, font);
        if (cache->evictedSinceFrameStart()) return;
    }
    const double h = std::max({title_sprite.height, lower_sprite.height, upper_sprite.height,
                               note_sprite.height, 14.0});
    const double height = 3*h + 30;
    const double x = QApplication::isRightToLeft() ? 12 : viewport.width()-width-12;
    const double y = std::max(12.0, viewport.height()-height-12);
    const quint32 foreground = theme.color(QPalette::WindowText).rgb();
    canvas->setWhiteTexel(cache->whiteU(), cache->whiteV());
    canvas->fillRoundedRect({x,y,width,height}, 5, theme.color(QPalette::Window).rgb());
    canvas->strokeRoundedRect({x,y,width,height}, 5, 1, theme.color(QPalette::Mid).rgb());
    canvas->sprite(x+8, y+5, title_sprite, foreground);
    QVector<quint32> colors;
    const auto &stops = networkSymbologyPaletteColors(palette);
    for (std::size_t i = 0; i < stops.size(); ++i)
        colors.append(stops[flipped ? stops.size()-1-i : i].rgb());
    if (raster.maximum() > 0) {
        canvas->fillHorizontalGradient({x+8,y+h+8,width-16,12}, 2, colors);
        canvas->sprite(x+8, y+h+22, lower_sprite, foreground);
        canvas->sprite(x+width-8-upper_sprite.width, y+h+22, upper_sprite, foreground);
        if (metric == Metric::ContributingArea &&
            mid_sprite.width/2 + std::max(lower_sprite.width, upper_sprite.width) + 12 < width/2)
            canvas->sprite(x+width/2-mid_sprite.width/2, y+h+22, mid_sprite, foreground);
    }
    canvas->sprite(x+8, y+2*h+25, note_sprite, foreground);
}
} // namespace RainfallDepthOverlay
