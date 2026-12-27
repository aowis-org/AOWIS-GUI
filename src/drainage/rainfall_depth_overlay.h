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

// Tessellate only the display triangles in the existing 2D HUD. Both
// triangle halves use the same smooth sampler as the globe tile texture.
inline constexpr int MaxSmoothSubdivisions=12;
inline void drawSmoothQuad(MapBgfxHudCanvas *canvas, double left,double top,double right,double bottom,
                           const std::array<float,4> &corners,double maximum,int n,
                           NetworkSymbologyPalette palette,bool flipped,quint32 alpha)
{
    constexpr int stride=MaxSmoothSubdivisions+1;
    std::array<quint32,stride*stride> colors{};
    for (int j=0;j<=n;++j)
        for (int i=0;i<=n;++i) {
            const auto sample=Rainfall::smoothQuadSample(corners,double(i)/n,double(j)/n);
            const quint32 a=quint32(std::lround((alpha>>24)*sample.coverage))<<24;
            if (a)
                colors[j*stride+i]=a | (networkSymbologyInterpolatedRampColor(sample.depth/maximum,palette,flipped).rgb() & 0x00ffffffu);
        }
    for (int j=0;j<n;++j) {
        const double y0=std::lerp(top,bottom,double(j)/n), y1=std::lerp(top,bottom,double(j+1)/n);
        for (int i=0;i<n;++i) {
            const double x0=std::lerp(left,right,double(i)/n), x1=std::lerp(left,right,double(i+1)/n);
            const quint32 a=colors[j*stride+i], b=colors[j*stride+i+1],
                          c=colors[(j+1)*stride+i], d=colors[(j+1)*stride+i+1];
            // Every subdivision uses NE--SW, including on the original
            // diagonal. A dry original triangle remains entirely dry.
            if ((a|b|c)>>24)
                canvas->fillConvexPolygonArgb({{x0,y0},{x0,y1},{x1,y0}},{a,c,b});
            if ((b|c|d)>>24)
                canvas->fillConvexPolygonArgb({{x1,y0},{x0,y1},{x1,y1}},{b,c,d});
        }
    }
}

inline std::size_t draw(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                        const Rainfall::DepthRaster &raster, const MapBgfx2d::Camera &camera,
                        const QSizeF &viewport, NetworkSymbologyPalette palette, bool flipped, int opacity,
                        Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth,
                        Rainfall::DepthDisplayMode mode = Rainfall::DepthDisplayMode::Engineering)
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
        int subdivisions=1;
        if (mode==Rainfall::DepthDisplayMode::Smooth) {
            // Bound HUD mesh complexity, not analysis size. Use one uniform
            // subdivision count so neighbouring quads share edge samples.
            int wet=0;
            for (int y=visible.y0;y<visible.y1;++y)
                for (int x=visible.x0;x<visible.x1;++x)
                    wet+=level.at(x,y)>0;
            if (wet==0) return visible.level;
            const double dy=Rainfall::screenY(view,g.north-(visible.y0+1)*g.step_lat)-
                            Rainfall::screenY(view,g.north-visible.y0*g.step_lat);
            const int desired=int(std::clamp(std::ceil(std::max(visible.dx,dy)/5.0),2.0,double(MaxSmoothSubdivisions)));
            const int budget=std::max(1,int(std::sqrt(32768.0/(2.0*wet))));
            subdivisions=std::min(desired,budget);
        }
        for (int y=visible.y0;y<visible.y1;++y) {
            const double top=Rainfall::screenY(view,g.north-y*g.step_lat);
            const double bottom=Rainfall::screenY(view,g.north-(y+1)*g.step_lat);
            for (int x=visible.x0;x<visible.x1;++x) {
                if (level.at(x,y)<=0) continue;
                // Unclipped vertex positions preserve interpolation when a
                // native quad is only partially visible on screen.
                const double left=visible.left+x*visible.dx, right=left+visible.dx;
                const auto corners=raster.nativeCorners(x,y);
                if (mode==Rainfall::DepthDisplayMode::Smooth) {
                    drawSmoothQuad(canvas,left,top,right,bottom,corners,maximum,subdivisions,palette,flipped,alpha);
                    continue;
                }
                const auto [nw,ne,sw,se]=corners;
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
                        Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth,
                        Rainfall::DepthDisplayMode mode = Rainfall::DepthDisplayMode::Engineering)
{
    std::vector<float> coverage;
    const auto values = Rainfall::depthTile(raster, zoom, x, y, mode, &coverage);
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
                const int a=coverage.empty() ? 255 : int(std::lround(255*coverage[std::size_t(row)*size+col]));
                // Premultiplied RGBA, matching the retained globe overlay.
                pixel[0] = color.red()*a/255; pixel[1] = color.green()*a/255;
                pixel[2] = color.blue()*a/255; pixel[3] = a;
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
                   Rainfall::RasterMetric metric = Rainfall::RasterMetric::StandingDepth,
                   Rainfall::DepthDisplayMode mode = Rainfall::DepthDisplayMode::Engineering)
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
                ? (mode==Rainfall::DepthDisplayMode::Smooth
                    ? text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Smooth display; overview maxima"))
                    : text(QT_TRANSLATE_NOOP("RainfallDepthOverlay", "Triangle depth; overview maxima")))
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
