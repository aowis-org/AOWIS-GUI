#pragma once

#include "drainage/rainfall_depth_view.h"

namespace Rainfall
{
inline constexpr int DepthTileSize = 256;

namespace Detail
{
struct CellRange { int begin = 0, end = 0; };

inline CellRange cellRange(double begin, double end, int count)
{
    begin = std::clamp(begin, 0.0, double(count));
    end = std::clamp(end, 0.0, double(count));
    if (end <= begin) return {};
    return {int(std::floor(begin)), int(std::ceil(end))};
}

// Exact maximum over the native cells intersecting a pixel footprint.
// The existing maximum pyramid prunes fully covered and dry blocks.
inline float blockMaximum(const std::vector<DepthLevel> &levels, std::size_t n,
                          int x, int y, CellRange xs, CellRange ys)
{
    const auto &level = levels[n];
    const auto &native = levels.front();
    const auto left = std::int64_t(x) * level.stride;
    const auto top = std::int64_t(y) * level.stride;
    const auto right = std::min(left + level.stride, std::int64_t(native.columns));
    const auto bottom = std::min(top + level.stride, std::int64_t(native.rows));
    if (left >= xs.end || right <= xs.begin || top >= ys.end || bottom <= ys.begin)
        return 0;
    const float value = level.at(x,y);
    if (value == 0 || n == 0 ||
        (left >= xs.begin && right <= xs.end && top >= ys.begin && bottom <= ys.end))
        return value;
    float maximum = 0;
    const auto &child = levels[n-1];
    for (int dy = 0; dy < 2 && 2*y+dy < child.rows; ++dy)
        for (int dx = 0; dx < 2 && 2*x+dx < child.columns; ++dx)
            maximum = std::max(maximum, blockMaximum(levels, n-1, 2*x+dx, 2*y+dy, xs, ys));
    return maximum;
}
inline float pixelMaximum(const std::vector<DepthLevel> &levels, CellRange xs, CellRange ys)
{
    if (xs.end <= xs.begin || ys.end <= ys.begin) return 0;
    const int extent = std::max(xs.end-xs.begin, ys.end-ys.begin);
    std::size_t n = 0;
    while (n+1 < levels.size() && levels[n].stride < extent) ++n;
    const int stride = levels[n].stride;
    float result = 0;
    for (int y = ys.begin/stride; y <= (ys.end-1)/stride; ++y)
        for (int x = xs.begin/stride; x <= (xs.end-1)/stride; ++x)
            result = std::max(result, blockMaximum(levels, n, x, y, xs, ys));
    return result;
}
} // namespace Detail

// Web Mercator XYZ, north-up. At native detail sample the original
// standing-depth triangles; at overview retain footprint maxima.
// Null/empty tiles distinguish no wet cells from a coloured zero value.
inline std::vector<float> depthTile(const DepthRaster &raster, int zoom, int x, int y,
                                    DepthDisplayMode mode=DepthDisplayMode::Engineering,
                                    std::vector<float> *coverage=nullptr)
{
    if (coverage) coverage->clear();
    if (!raster.sealed() || raster.maximum() <= 0 || zoom < 0 || zoom > 30)
        return {};
    const int tiles = 1 << zoom;
    if (x < 0 || y < 0 || x >= tiles || y >= tiles) return {};
    const auto &g = raster.geometry();
    const auto lon = [=](int p) { return 360.0 * (x + double(p)/DepthTileSize)/tiles - 180.0; };
    const auto lat = [=](int p) { return latitudeAtY((y + double(p)/DepthTileSize)/tiles); };
    if (lon(DepthTileSize) <= g.west || lon(0) >= g.east() ||
        lat(DepthTileSize) >= g.north || lat(0) <= g.south()) return {};

    if (detailAtScale(raster,double(tiles)*DepthTileSize)) {
        double xs[DepthTileSize], ys[DepthTileSize];
        for (int p=0; p<DepthTileSize; ++p) {
            xs[p]=(lon(p)+(lon(p+1)-lon(p))*.5-g.west)/g.step_lon;
            ys[p]=nativeMercatorRow(g,(y+(p+.5)/DepthTileSize)/tiles);
        }
        std::vector<float> output(DepthTileSize*DepthTileSize);
        const bool smooth=mode==DepthDisplayMode::Smooth;
        if (smooth && coverage) coverage->resize(output.size());
        bool wet=false;
        for (int row=0; row<DepthTileSize; ++row)
            for (int col=0; col<DepthTileSize; ++col) {
                const auto i=std::size_t(row)*DepthTileSize+col;
                if (smooth) {
                    const auto sample=raster.smoothNativeTriangleSample(xs[col],ys[row]);
                    output[i]=sample.depth;
                    if (coverage) (*coverage)[i]=sample.coverage;
                } else {
                    output[i]=raster.nativeTriangleDepth(xs[col],ys[row]);
                }
                wet |= output[i]>0;
            }
        if (!wet) {
            if (coverage) coverage->clear();
            return {};
        }
        return output;
    }

    Detail::CellRange xs[DepthTileSize], ys[DepthTileSize];
    for (int p = 0; p < DepthTileSize; ++p) {
        xs[p] = Detail::cellRange((lon(p)-g.west)/g.step_lon,
                                  (lon(p+1)-g.west)/g.step_lon, g.columns);
        ys[p] = Detail::cellRange((g.north-lat(p))/g.step_lat,
                                  (g.north-lat(p+1))/g.step_lat, g.rows);
    }
    std::vector<float> output(DepthTileSize * DepthTileSize);
    bool wet = false;
    for (int row = 0; row < DepthTileSize; ++row) {
        if (ys[row].end <= ys[row].begin) continue;
        for (int col = 0; col < DepthTileSize; ++col) {
            const float value = Detail::pixelMaximum(raster.levels(), xs[col], ys[row]);
            output[std::size_t(row)*DepthTileSize+col] = value;
            wet |= value > 0;
        }
    }
    if (!wet) return {};
    return output;
}

// The pixels of a tile whose centre is on the raster.
struct TilePixels
{
    int left = 0, right = DepthTileSize, top = 0, bottom = DepthTileSize;
    bool none() const { return left == right || top == bottom; }
    bool all() const { return left == 0 && top == 0 && right == DepthTileSize && bottom == DepthTileSize; }
};

inline TilePixels tilePixels(const DepthGeometry &g, int zoom, int x, int y)
{
    TilePixels pixels;
    const double tiles = std::exp2(zoom);
    const auto longitude = [&](int column) { return 360.0*(x + (column+.5)/DepthTileSize)/tiles - 180.0; };
    const auto latitude = [&](int row) { return latitudeAtY((y + (row+.5)/DepthTileSize)/tiles); };
    while (pixels.left < pixels.right && longitude(pixels.left) < g.west) ++pixels.left;
    while (pixels.left < pixels.right && longitude(pixels.right-1) >= g.east()) --pixels.right;
    while (pixels.top < pixels.bottom && latitude(pixels.top) > g.north) ++pixels.top;
    while (pixels.top < pixels.bottom && latitude(pixels.bottom-1) <= g.south()) --pixels.bottom;
    return pixels;
}

// The tile of a result of which a part is known in finer detail. Drawn like
// any other: empty when it is dry.
inline std::vector<float> depthTileWithDetail(const DepthRaster &raster, const DepthRaster &detail,
                                              int zoom, int x, int y)
{
    const TilePixels pixels = tilePixels(detail.geometry(), zoom, x, y);
    if (pixels.all()) return depthTile(detail, zoom, x, y);
    std::vector<float> values = depthTile(raster, zoom, x, y);
    if (pixels.none()) return values;
    const std::vector<float> finer = depthTile(detail, zoom, x, y);
    if (values.empty()) {
        if (finer.empty()) return values;
        values.assign(std::size_t(DepthTileSize)*DepthTileSize, 0.0f);
    }
    for (int row = pixels.top; row < pixels.bottom; ++row)
        for (int column = pixels.left; column < pixels.right; ++column) {
            const std::size_t i = std::size_t(row)*DepthTileSize + column;
            values[i] = finer.empty() ? 0.0f : finer[i];
        }
    return values;
}
} // namespace Rainfall
