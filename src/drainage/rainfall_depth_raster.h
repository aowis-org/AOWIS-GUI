#pragma once

#include "drainage/rainfall_raster_metric.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace Rainfall
{
struct DepthGeometry
{
    int columns = 0, rows = 0;
    double west = 0, north = 0, step_lon = 0, step_lat = 0;
    bool sample_centres = false; // original DEM samples at cell centres
    // Actual mesh quads between adjacent source vertices. This is display
    // geometry only; never use it for server raster windows or inspection.
    DepthGeometry displayQuads() const {
        if (!sample_centres) return *this;
        return {columns-1,rows-1,west+step_lon*.5,north-step_lat*.5,step_lon,step_lat,false};
    }
    double east() const { return west + columns * step_lon; }
    double south() const { return north - rows * step_lat; }
    bool valid() const {
        constexpr double tolerance = 1e-8;
        return columns > 0 && rows > 0 && (!sample_centres || (columns>=2 && rows>=2))
            && std::isfinite(west) && std::isfinite(north)
            && std::isfinite(step_lon) && step_lon > 0 && std::isfinite(step_lat) && step_lat > 0
            && west >= -180.0 - tolerance && east() <= 180.0 + tolerance
            && north <= 85.0 + tolerance && south() >= -85.0 - tolerance
            && east() > west && south() < north;
    }
};

struct DepthWindow { int x = 0, y = 0, width = 0, height = 0; };

inline DepthWindow nextWindow(const DepthGeometry &g, int x, int y)
{
    if (x < 0 || y < 0 || x >= g.columns || y >= g.rows) return {};
    constexpr int extent = 512; // transport window, not a solver cell limit
    return {x, y, std::min(extent, g.columns - x), std::min(extent, g.rows - y)};
}

// A result of any size is shown with at most this many cells; the raster
// with its overviews then takes some 130 MB.
inline constexpr std::int64_t MaximumDisplayCells = 25000000;

// Blocks of stride x stride cells to download so that at most maximum remain.
inline int overviewStride(const DepthGeometry &g, std::int64_t maximum = MaximumDisplayCells)
{
    int stride = 1;
    while (((std::int64_t(g.columns) + stride - 1) / stride)
               * ((std::int64_t(g.rows) + stride - 1) / stride) > maximum)
        ++stride;
    return stride;
}

// The grid of these blocks. The last ones can reach beyond the result; where
// the map ends there, they are left out.
inline DepthGeometry overviewGeometry(const DepthGeometry &g, int stride)
{
    if (stride <= 1) return g;
    DepthGeometry overview{(g.columns + stride - 1) / stride, (g.rows + stride - 1) / stride,
                           g.west, g.north, g.step_lon * stride, g.step_lat * stride, false};
    if (!overview.valid()) {
        overview.columns = g.columns / stride;
        overview.rows = g.rows / stride;
    }
    return overview;
}

// The cells of the result behind a window of blocks.
inline DepthWindow sourceWindow(const DepthGeometry &g, const DepthWindow &w, int stride)
{
    const int x = w.x * stride, y = w.y * stride;
    return {x, y, std::min(w.width * stride, g.columns - x), std::min(w.height * stride, g.rows - y)};
}

struct DepthLevel {
    int columns = 0, rows = 0, stride = 1;
    std::vector<float> depths;
    float at(int x, int y) const { return depths[std::size_t(y) * columns + x]; }
};

enum class DepthDisplayMode { Engineering, Smooth };

struct SmoothDepthSample {
    float depth=0;
    float coverage=0; // visual opacity only, not a wetted-area fraction
};

// Bounded cubic easing of the triangle's barycentric weights. Positive
// weights stay positive; zero weights stay zero. Normalization preserves
// constant fields, exact source nodes and continuity across shared edges.
// The separately eased wet-node support only feathers the display opacity,
// never creates water or changes the server's reported depth or volume.
inline SmoothDepthSample smoothTriangleSample(const std::array<float,3> &depths,
                                             const std::array<double,3> &weights)
{
    const auto ease=[](double t){return t*t*(3-2*t);};
    double sum=0, depth=0, wet=0;
    for (std::size_t i=0;i<3;++i) {
        const double w=ease(std::clamp(weights[i],0.0,1.0));
        depth+=w*depths[i];
        sum+=w;
        if (depths[i]>0) wet+=weights[i];
    }
    if (!(wet>0) || !(sum>0)) return {};
    return {float(std::clamp(depth/sum,0.0,double(std::max({depths[0],depths[1],depths[2]})))),
            float(ease(std::clamp(wet,0.0,1.0)))};
}

// NW, NE, SW, SE in the original terrain quad, in mesh UV space.
inline SmoothDepthSample smoothQuadSample(const std::array<float,4> &corners,
                                         double u,double v)
{
    const auto [nw,ne,sw,se]=corners;
    return u+v<=1 ? smoothTriangleSample({nw,ne,sw},{1-u-v,u,v})
                  : smoothTriangleSample({se,ne,sw},{u+v-1,1-v,1-u});
}

// Immutable after seal(). Raw level is north-to-south source pixels. Each
// subsequent level stores the maximum of a 2x2 block, preserving small wet
// areas on overview maps rather than averaging them away.
class DepthRaster
{
public:
    explicit DepthRaster(DepthGeometry g) : geometry_(g) {
        if (!g.valid()) throw std::invalid_argument("Invalid depth raster geometry");
        DepthLevel level{g.columns, g.rows, 1, {}};
        if (std::size_t(g.columns) > level.depths.max_size() / std::size_t(g.rows))
            throw std::length_error("Depth raster cannot fit in address space");
        level.depths.resize(std::size_t(g.columns) * g.rows, std::numeric_limits<float>::quiet_NaN());
        levels_.push_back(std::move(level));
    }
    const DepthGeometry &geometry() const { return geometry_; }
    const std::vector<DepthLevel> &levels() const { return levels_; }
    bool sealed() const { return sealed_; }
    bool cornerMaximumDisplay() const { return corner_maximum_display_; }
    bool hasNativeNodeDepths() const { return sealed_ && !native_nodes_.empty(); }
    // NW, NE, SW, SE; the original terrain mesh splits along NE--SW.
    std::array<float,4> nativeCorners(int x, int y) const {
        const auto stride = std::size_t(geometry_.columns)+1;
        const auto i = std::size_t(y)*stride+x;
        return {native_nodes_[i],native_nodes_[i+1],native_nodes_[i+stride],native_nodes_[i+stride+1]};
    }
    // x/y in native quad units, with the local fraction measured in the
    // mesh's Web Mercator texture coordinates. Never interpolate across
    // the opposite diagonal or extend outside the original node lattice.
    float nativeTriangleDepth(double x, double y) const {
        if (!hasNativeNodeDepths() || !std::isfinite(x) || !std::isfinite(y) ||
            x<0 || y<0 || x>geometry_.columns || y>geometry_.rows) return 0;
        const int col=std::min(int(x),geometry_.columns-1);
        const int row=std::min(int(y),geometry_.rows-1);
        const double u=x-col, v=y-row;
        const auto [nw,ne,sw,se]=nativeCorners(col,row);
        return float(u+v<=1 ? (1-u-v)*nw+u*ne+v*sw
                            : (u+v-1)*se+(1-v)*ne+(1-u)*sw);
    }
    SmoothDepthSample smoothNativeTriangleSample(double x,double y) const {
        if (!hasNativeNodeDepths() || !std::isfinite(x) || !std::isfinite(y) ||
            x<0 || y<0 || x>geometry_.columns || y>geometry_.rows) return {};
        const int col=std::min(int(x),geometry_.columns-1);
        const int row=std::min(int(y),geometry_.rows-1);
        return smoothQuadSample(nativeCorners(col,row),x-col,y-row);
    }
    float maximum() const { return sealed_ ? levels_.back().depths.front() : 0.0f; }

    bool write(DepthWindow w, const char *bytes, std::size_t size,
               RasterMetric metric = RasterMetric::StandingDepth) {
        const auto sample_size = std::size_t(sampleBytes(metric));
        static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
        static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);
        if (sealed_ || !bytes || w.x < 0 || w.y < 0 || w.width <= 0 || w.height <= 0
            || w.x >= geometry_.columns || w.y >= geometry_.rows
            || w.width > geometry_.columns - w.x || w.height > geometry_.rows - w.y
            || std::size_t(w.width) > std::numeric_limits<std::size_t>::max() / sample_size / std::size_t(w.height)
            || size != std::size_t(w.width) * w.height * sample_size) return false;
        auto &level = levels_.front();
        for (int row = 0; row < w.height; ++row) {
            for (int col = 0; col < w.width; ++col) {
                const auto offset = (std::size_t(row) * w.width + col) * sample_size;
                const auto *p = reinterpret_cast<const unsigned char *>(bytes + offset);
                std::uint64_t bits = 0;
                for (std::size_t i = 0; i < sample_size; ++i)
                    bits |= std::uint64_t(p[i]) << (8*i);
                const double value = sample_size == 4
                    ? double(std::bit_cast<float>(std::uint32_t(bits))) : std::bit_cast<double>(bits);
                // Float32 is the visualization cache only. Reject invalid or
                // out-of-range values before conversion, rather than silently painting zero.
                if (!std::isfinite(value) || value < 0 ||
                    value > std::numeric_limits<float>::max()) return false;
                const float display = float(value);
                if (value > 0 && display == 0) return false;
                level.depths[std::size_t(w.y + row) * level.columns + w.x + col] = display;
            }
        }
        return true;
    }

    bool seal(RasterMetric metric = RasterMetric::StandingDepth) {
        if (sealed_) return true;
        for (float value : levels_.front().depths)
            if (!std::isfinite(value) || value < 0) return false;
        if (geometry_.sample_centres) {
            // Retain original standing-depth nodes for close-range triangle
            // interpolation. Other metrics and the overview retain maxima.
            // In-place compaction: target index never exceeds the NW source
            // index and cannot overwrite a sample needed by a later quad.
            auto &base=levels_.front();
            if (metric == RasterMetric::StandingDepth) native_nodes_=base.depths;
            const auto quad=geometry_.displayQuads();
            const int stride=base.columns;
            for (int y=0;y<quad.rows;++y)
                for (int x=0;x<quad.columns;++x) {
                    const auto i=std::size_t(y)*stride+x;
                    base.depths[std::size_t(y)*quad.columns+x]=std::max({
                        base.depths[i],base.depths[i+1],
                        base.depths[i+stride],base.depths[i+stride+1]});
                }
            base.depths.resize(std::size_t(quad.columns)*quad.rows);
            base.columns=quad.columns;
            base.rows=quad.rows;
            geometry_=quad;
            corner_maximum_display_=true;
        }
        while (levels_.back().columns > 1 || levels_.back().rows > 1) {
            const auto &source = levels_.back();
            if (source.stride > std::numeric_limits<int>::max() / 2)
                throw std::length_error("Depth raster overview stride overflow");
            DepthLevel next{source.columns / 2 + source.columns % 2,
                            source.rows / 2 + source.rows % 2, source.stride * 2, {}};
            next.depths.resize(std::size_t(next.columns) * next.rows);
            for (int y = 0; y < next.rows; ++y) {
                for (int x = 0; x < next.columns; ++x) {
                    float value = 0;
                    for (int dy = 0; dy < 2 && 2*y + dy < source.rows; ++dy)
                        for (int dx = 0; dx < 2 && 2*x + dx < source.columns; ++dx)
                            value = std::max(value, source.at(2*x+dx, 2*y+dy));
                    next.depths[std::size_t(y)*next.columns+x] = value;
                }
            }
            levels_.push_back(std::move(next));
        }
        sealed_ = true;
        return true;
    }
private:
    DepthGeometry geometry_;
    std::vector<DepthLevel> levels_;
    std::vector<float> native_nodes_;
    bool sealed_ = false;
    bool corner_maximum_display_ = false;
};
} // namespace Rainfall
