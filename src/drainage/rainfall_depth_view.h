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

inline double screenY(const DepthView &v, double latitude)
{
    return v.height * 0.5 + (mercatorY(latitude) - v.center_y) * v.world_pixels;
}

inline VisibleDepth visibleDepth(const DepthRaster &raster, const DepthView &v)
{
    VisibleDepth visible;
    if (!raster.sealed() || !(v.width > 0) || !(v.height > 0) ||
        !(v.world_pixels > 0) || !std::isfinite(v.world_pixels)) return visible;
    const auto &g = raster.geometry();
    const double west_x = (g.west + 180.0) / 360.0;
    const double east_x = (g.east() + 180.0) / 360.0;
    // Keep a single continuous world copy, including cells ending at 180°.
    const double shift = std::round(v.center_x - (west_x + east_x) * 0.5);
    visible.left = v.width * 0.5 + (west_x + shift - v.center_x) * v.world_pixels;
    visible.dx = g.step_lon / 360.0 * v.world_pixels;
    if (!(visible.dx > 0)) return visible;
    if (visible.left >= v.width || visible.left + visible.dx*g.columns <= 0 ||
        screenY(v, g.north) >= v.height || screenY(v, g.south()) <= 0) return visible;
    const double top_lat = latitudeAtY(v.center_y - v.height * 0.5 / v.world_pixels);
    const double bottom_lat = latitudeAtY(v.center_y + v.height * 0.5 / v.world_pixels);
    const double x0 = std::clamp(-visible.left / visible.dx, 0.0, double(g.columns));
    const double x1 = std::clamp((v.width-visible.left) / visible.dx, 0.0, double(g.columns));
    const double y0 = std::clamp((g.north-top_lat) / g.step_lat, 0.0, double(g.rows));
    const double y1 = std::clamp((g.north-bottom_lat) / g.step_lat, 0.0, double(g.rows));
    if (x1 <= x0 || y1 <= y0) return visible;
    // Bound the *draw list*, not the analysis size. Larger views select a
    // maximum-depth overview level instead of dropping or randomly sampling cells.
    constexpr std::int64_t draw_budget = 16000;
    const double dy = screenY(v, g.north-g.step_lat) - screenY(v, g.north);
    for (std::size_t n = 0; n < raster.levels().size(); ++n) {
        const auto &l = raster.levels()[n];
        visible.level = n;
        visible.x0 = std::clamp(int(std::floor(x0/l.stride)), 0, l.columns);
        visible.x1 = std::clamp(int(std::ceil(x1/l.stride)), 0, l.columns);
        visible.y0 = std::clamp(int(std::floor(y0/l.stride)), 0, l.rows);
        visible.y1 = std::clamp(int(std::ceil(y1/l.stride)), 0, l.rows);
        const auto count = std::int64_t(visible.x1-visible.x0) * (visible.y1-visible.y0);
        if (count <= draw_budget && std::max(visible.dx, dy)*l.stride >= 1.0) break;
    }
    return visible;
}

inline CellRect cellRect(const DepthGeometry &g, const DepthView &v, const VisibleDepth &visible,
                         int stride, int x, int y)
{
    const double col0 = double(x)*stride, col1 = std::min(double(g.columns), double(x+1)*stride);
    const double row0 = double(y)*stride, row1 = std::min(double(g.rows), double(y+1)*stride);
    return {std::clamp(visible.left + col0*visible.dx, 0.0, v.width),
            std::clamp(screenY(v, g.north-row0*g.step_lat), 0.0, v.height),
            std::clamp(visible.left + col1*visible.dx, 0.0, v.width),
            std::clamp(screenY(v, g.north-row1*g.step_lat), 0.0, v.height)};
}
} // namespace Rainfall
