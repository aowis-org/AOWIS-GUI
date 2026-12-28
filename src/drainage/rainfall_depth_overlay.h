#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_heatmap.h"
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

inline Rainfall::DepthView viewOf(const MapBgfx2d::Camera &camera, const QSizeF &viewport)
{
    return {camera.center.x, camera.center.y, camera.world_pixels, viewport.width(), viewport.height()};
}

// The raster on the screen, clipped to it; empty when it is out of sight.
inline Rainfall::CellRect screenRect(const Rainfall::DepthRaster &raster, const Rainfall::DepthView &view)
{
    const Rainfall::VisibleGrid grid = Rainfall::visibleGrid(raster.geometry(), view);
    if (!grid.valid()) return {0, 0, 0, 0};
    Rainfall::VisibleDepth whole;
    whole.left = grid.left;
    whole.dx = grid.dx;
    const Rainfall::DepthGeometry &g = raster.geometry();
    const Rainfall::CellRect first = Rainfall::cellRect(g, view, whole, 1, 0, 0);
    const Rainfall::CellRect last = Rainfall::cellRect(g, view, whole, 1, g.columns-1, g.rows-1);
    return {first.left, first.top, last.right, last.bottom};
}

// Colours run up to maximum. Nothing is drawn in the hole, which is filled by
// a finer raster: both are translucent. The view may reach beyond the screen;
// how fine the cells are only depends on what is on the screen.
inline std::size_t drawRaster(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                              const Rainfall::DepthRaster &raster, double maximum,
                              const Rainfall::CellRect &hole, const Rainfall::DepthView &view,
                              const Rainfall::DepthView &screen, const Rainfall::HeatmapStyle &style)
{
    const auto visible = Rainfall::visibleDepth(raster, view, screen);
    const auto shown = Rainfall::visibleDepth(raster, screen);
    const auto &on_screen = shown.cells() > 0 ? shown : visible;
    if (!raster.sealed() || !(maximum > 0) || style.opacity_percent <= 0) return visible.level;
    const auto &level = raster.levels()[visible.level];
    canvas->setWhiteTexel(cache->whiteU(), cache->whiteV());
    const quint32 alpha = quint32(std::clamp(style.opacity_percent, 0, 100)*255/100) << 24;
    if (visible.level==0 && on_screen.cells()<=Rainfall::MaximumInterpolatedCells
        && Rainfall::detailAtScale(raster,view.world_pixels)) {
        const auto &g=raster.geometry();
        int subdivisions=1;
        if (style.mode==Rainfall::DepthDisplayMode::Smooth) {
            // Bound HUD mesh complexity, not analysis size. Use one uniform
            // subdivision count so neighbouring quads share edge samples.
            int wet=0;
            for (int y=on_screen.y0;y<on_screen.y1;++y)
                for (int x=on_screen.x0;x<on_screen.x1;++x)
                    wet+=level.at(x,y)>0;
            const double dy=Rainfall::screenY(view,g.north-(on_screen.y0+1)*g.step_lat)-
                            Rainfall::screenY(view,g.north-on_screen.y0*g.step_lat);
            const int desired=int(std::clamp(std::ceil(std::max(visible.dx,dy)/5.0),2.0,double(MaxSmoothSubdivisions)));
            const int budget=std::max(1,int(std::sqrt(32768.0/(2.0*std::max(1,wet)))));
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
                if (style.mode==Rainfall::DepthDisplayMode::Smooth) {
                    drawSmoothQuad(canvas,left,top,right,bottom,corners,maximum,subdivisions,style.palette,style.palette_flipped,alpha);
                    continue;
                }
                const auto [nw,ne,sw,se]=corners;
                const DepthVertex a{{left,top},nw/maximum}, b{{right,top},ne/maximum},
                                  c{{left,bottom},sw/maximum}, d{{right,bottom},se/maximum};
                drawDepthTriangle(canvas,{a,c,b},style.palette,style.palette_flipped,alpha);
                drawDepthTriangle(canvas,{b,c,d},style.palette,style.palette_flipped,alpha);
            }
        }
        return visible.level;
    }
    std::array<quint32, 256> colors;
    for (std::size_t i = 0; i < colors.size(); ++i)
        colors[i] = alpha | (networkSymbologyInterpolatedRampColor(double(i)/255, style.palette, style.palette_flipped).rgb() & 0x00ffffffu);
    const Rainfall::RampIndex ramp(style.metric, maximum);
    // Tens of thousands of cells per frame: unlike fillRect(), a sprite of the
    // white texel needs no temporary outline.
    MapBgfxHudSprite solid;
    solid.valid = true;
    solid.u0 = solid.u1 = cache->whiteU();
    solid.v0 = solid.v1 = cache->whiteV();
    const auto fill = [&](double left, double top, double right, double bottom, quint32 color) {
        canvas->sprite(MapBgfxHudRect{left, top, right-left, bottom-top}, solid, color);
    };
    for (int y = visible.y0; y < visible.y1; ++y) {
        // The projection of the latitude is the same for the whole row.
        const auto row = Rainfall::cellRect(raster.geometry(), view, visible, level.stride, visible.x0, y);
        for (int x = visible.x0; x < visible.x1; ++x) {
            const float depth = level.at(x,y);
            if (!(depth > 0)) continue; // dry source cells are transparent
            const auto [left, right] = Rainfall::cellColumn(raster.geometry(), view, visible, level.stride, x);
            const quint32 color = colors[ramp(depth)];
            if (left >= hole.right || right <= hole.left || row.top >= hole.bottom || row.bottom <= hole.top) {
                fill(left, row.top, right, row.bottom, color);
                continue;
            }
            // What is left of the cell around the hole; often nothing.
            const double middle_top = std::max(row.top, hole.top);
            const double middle_bottom = std::min(row.bottom, hole.bottom);
            fill(left, row.top, right, middle_top, color);
            fill(left, middle_top, hole.left, middle_bottom, color);
            fill(hole.right, middle_top, right, middle_bottom, color);
            fill(left, middle_bottom, right, row.bottom, color);
        }
    }
    return visible.level;
}

// The whole result, and in its place the finer detail of a part of it, if any.
// Returns the overview level of the whole. The screen is in the middle of the
// viewport, and smaller where the drawing is going to be moved with the map.
inline std::size_t draw(MapBgfxHudCanvas *canvas, MapBgfxHudTextCache *cache,
                        const Rainfall::DepthRaster &raster, const MapBgfx2d::Camera &camera,
                        const QSizeF &viewport, const QSizeF &screen_size, const Rainfall::HeatmapStyle &style,
                        const Rainfall::DepthRaster *detail = nullptr)
{
    const Rainfall::DepthView view = viewOf(camera, viewport);
    const Rainfall::DepthView screen = viewOf(camera, screen_size);
    const Rainfall::CellRect part = detail != nullptr
        ? screenRect(*detail, view) : Rainfall::CellRect{0, 0, 0, 0};
    const std::size_t level = drawRaster(canvas, cache, raster, raster.maximum(), part, view, screen, style);
    if (detail != nullptr)
        drawRaster(canvas, cache, *detail, raster.maximum(), {0, 0, 0, 0}, view, screen, style);
    return level;
}

inline QImage tileImage(const Rainfall::DepthRaster &raster, int zoom, int x, int y,
                        const Rainfall::HeatmapStyle &style, const Rainfall::DepthRaster *detail = nullptr)
{
    std::vector<float> coverage;
    // Only overviews have details, and those are not smoothed.
    const auto values = detail != nullptr
        ? Rainfall::depthTileWithDetail(raster, *detail, zoom, x, y)
        : Rainfall::depthTile(raster, zoom, x, y, style.mode, &coverage);
    if (values.empty()) return {};
    constexpr int size = Rainfall::DepthTileSize;
    QImage image(size, size, QImage::Format_RGBA8888_Premultiplied);
    if (image.isNull()) return {};
    std::array<QColor, 256> colors;
    for (std::size_t i = 0; i < colors.size(); ++i)
        colors[i] = networkSymbologyInterpolatedRampColor(double(i)/255, style.palette, style.palette_flipped);
    const Rainfall::RampIndex ramp(style.metric, raster.maximum());
    for (int row = 0; row < size; ++row) {
        uchar *pixel = image.scanLine(row);
        for (int col = 0; col < size; ++col, pixel += 4) {
            const float value = values[std::size_t(row)*size+col];
            if (value > 0) {
                const auto &color = colors[ramp(value)];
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

} // namespace RainfallDepthOverlay
