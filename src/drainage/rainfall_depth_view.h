#pragma once

#include "drainage/rainfall_depth_raster.h"
#include <numbers>

namespace Rainfall
{
// Continuous Web Mercator view, matching the renderer's 2D camera.
// Pixel extents here are logical screen pixels, independent of DPI.
struct DepthView
{
    double center_x, center_y, world_pixels, width, height;
};
struct CellRect { double left, top, right, bottom; };
struct VisibleDepth
{
    std::size_t level = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double left = 0, dx = 0;
    std::int64_t cells() const { return std::int64_t(x1-x0) * (y1-y0); }
};

inline double mercatorY(double latitude)
{
    const double sine = std::sin(latitude * std::numbers::pi / 180.0);
    return 0.5 - std::log((1.0 + sine) / (1.0 - sine)) / (4.0 * std::numbers::pi);
}

inline double latitudeAtY(double y)
{
    return std::atan(std::sinh(std::numbers::pi * (1.0 - 2.0 * std::clamp(y, 0.0, 1.0))))
        * 180.0 / std::numbers::pi;
}

// Fractional row in the same UV space as the bgfx native DEM mesh.
// Longitude is already linear in Web Mercator.
inline double nativeMercatorRow(const DepthGeometry &g, double y)
{
    const double row=(g.north-latitudeAtY(y))/g.step_lat;
    if (row<0 || row>g.rows) return row;
    const int i=std::min(int(row),g.rows-1);
    const double top=mercatorY(g.north-i*g.step_lat);
    const double bottom=mercatorY(g.north-(i+1)*g.step_lat);
    return i+std::clamp((y-top)/(bottom-top),0.0,1.0);
}

// A minimum of two display pixels per native quad in both axes; smaller
// footprints use the existing conservative maximum overview.
inline bool detailAtScale(const DepthRaster &raster, double pixelsPerWorld)
{
    if (!raster.hasNativeNodeDepths()) return false;
    const auto &g=raster.geometry();
    const double minLat=std::clamp(0.0,g.south(),g.north);
    return pixelsPerWorld*g.step_lon/360.0>=2 &&
           pixelsPerWorld*(mercatorY(minLat-g.step_lat*.5)-
                           mercatorY(minLat+g.step_lat*.5))>=2;
}

inline double screenY(const DepthView &v, double latitude)
{
    return v.height * 0.5 + (mercatorY(latitude) - v.center_y) * v.world_pixels;
}

// Shared continuous cell extents used by the heatmap and engineering grid.
// x/y are fractional cell-edge indices, clipped to the domain.
struct VisibleGrid
{
    double left=0, dx=0, x0=0, x1=0, y0=0, y1=0;
    bool valid() const { return dx>0 && x1>x0 && y1>y0; }
};

inline VisibleGrid visibleGrid(const DepthGeometry &g, const DepthView &v)
{
    VisibleGrid visible;
    if (!g.valid() || !(v.width>0) || !(v.height>0) ||
        !(v.world_pixels>0) || !std::isfinite(v.world_pixels)) return visible;
    const double west_x=(g.west+180.0)/360.0;
    const double east_x=(g.east()+180.0)/360.0;
    const double shift=std::round(v.center_x-(west_x+east_x)*.5);
    visible.left=v.width*.5+(west_x+shift-v.center_x)*v.world_pixels;
    visible.dx=g.step_lon/360.0*v.world_pixels;
    if (!(visible.dx>0) || visible.left>=v.width ||
        visible.left+visible.dx*g.columns<=0 || screenY(v,g.north)>=v.height ||
        screenY(v,g.south())<=0) return visible;
    const double top_lat=latitudeAtY(v.center_y-v.height*.5/v.world_pixels);
    const double bottom_lat=latitudeAtY(v.center_y+v.height*.5/v.world_pixels);
    visible.x0=std::clamp(-visible.left/visible.dx,0.0,double(g.columns));
    visible.x1=std::clamp((v.width-visible.left)/visible.dx,0.0,double(g.columns));
    visible.y0=std::clamp((g.north-top_lat)/g.step_lat,0.0,double(g.rows));
    visible.y1=std::clamp((g.north-bottom_lat)/g.step_lat,0.0,double(g.rows));
    return visible;
}

// Bounds of the *draw list*, not of the analysis. A 1600 x 1000 map shows
// blocks of 5 to 10 pixels with this many cells. Everything on the map shares
// one draw list of at most MapBgfxHudCanvas::MaximumVertices; beyond that
// nothing is drawn at all, and each finer level takes four times the vertices.
inline constexpr std::int64_t MaximumDrawnCells = 64000;
// Triangles interpolated between the DEM nodes take several times the vertices
// of a plain cell. More native cells than this are drawn as plain cells.
inline constexpr std::int64_t MaximumInterpolatedCells = 16000;
// The globe draws into textures, where only the size of a download counts.
inline constexpr std::int64_t MaximumGlobeCells = 400000;

// The cells in a view v around the screen, on the level that suits the screen.
inline VisibleDepth visibleDepth(const DepthRaster &raster, const DepthView &v, const DepthView &screen)
{
    VisibleDepth visible;
    if (!raster.sealed()) return visible;
    const auto &g=raster.geometry();
    const auto grid=visibleGrid(g,v);
    if (!grid.valid()) return visible;
    visible.left=grid.left;
    visible.dx=grid.dx;
    // The raster may be beside the screen, but near enough to be drawn already.
    const auto shown=visibleGrid(g,screen);
    const auto &counted=shown.valid() ? shown : grid;
    const auto cellsOf=[&](const VisibleGrid &part, const DepthLevel &l) {
        visible.x0 = std::clamp(int(std::floor(part.x0/l.stride)), 0, l.columns);
        visible.x1 = std::clamp(int(std::ceil(part.x1/l.stride)), 0, l.columns);
        visible.y0 = std::clamp(int(std::floor(part.y0/l.stride)), 0, l.rows);
        visible.y1 = std::clamp(int(std::ceil(part.y1/l.stride)), 0, l.rows);
    };
    // Larger views select a maximum-depth overview level instead of dropping
    // or randomly sampling cells.
    const double dy = screenY(v, g.north-g.step_lat) - screenY(v, g.north);
    for (std::size_t n = 0; n < raster.levels().size(); ++n) {
        const auto &l = raster.levels()[n];
        visible.level = n;
        cellsOf(counted, l);
        if (visible.cells() <= MaximumDrawnCells && std::max(visible.dx, dy)*l.stride >= 1.0) break;
    }
    cellsOf(grid, raster.levels()[visible.level]);
    return visible;
}

inline VisibleDepth visibleDepth(const DepthRaster &raster, const DepthView &v)
{
    return visibleDepth(raster, v, v);
}

// Left and right edge of a column of blocks.
inline std::pair<double, double> cellColumn(const DepthGeometry &g, const DepthView &v,
                                            const VisibleDepth &visible, int stride, int x)
{
    const double col0 = double(x)*stride, col1 = std::min(double(g.columns), double(x+1)*stride);
    return {std::clamp(visible.left + col0*visible.dx, 0.0, v.width),
            std::clamp(visible.left + col1*visible.dx, 0.0, v.width)};
}

inline CellRect cellRect(const DepthGeometry &g, const DepthView &v, const VisibleDepth &visible,
                         int stride, int x, int y)
{
    const auto [left, right] = cellColumn(g, v, visible, stride, x);
    const double row0 = double(y)*stride, row1 = std::min(double(g.rows), double(y+1)*stride);
    return {left, std::clamp(screenY(v, g.north-row0*g.step_lat), 0.0, v.height),
            right, std::clamp(screenY(v, g.north-row1*g.step_lat), 0.0, v.height)};
}
} // namespace Rainfall
