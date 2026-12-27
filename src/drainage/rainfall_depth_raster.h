#pragma once

#include <algorithm>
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
    double east() const { return west + columns * step_lon; }
    double south() const { return north - rows * step_lat; }
    bool valid() const {
        constexpr double tolerance = 1e-8;
        return columns > 0 && rows > 0 && std::isfinite(west) && std::isfinite(north)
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

struct DepthLevel {
    int columns = 0, rows = 0, stride = 1;
    std::vector<float> depths;
    float at(int x, int y) const { return depths[std::size_t(y) * columns + x]; }
};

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
    float maximum() const { return sealed_ ? levels_.back().depths.front() : 0.0f; }

    bool write(DepthWindow w, const char *bytes, std::size_t size) {
        static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
        if (sealed_ || !bytes || w.x < 0 || w.y < 0 || w.width <= 0 || w.height <= 0
            || w.x >= geometry_.columns || w.y >= geometry_.rows
            || w.width > geometry_.columns - w.x || w.height > geometry_.rows - w.y
            || std::size_t(w.width) > std::numeric_limits<std::size_t>::max() / 4 / std::size_t(w.height)
            || size != std::size_t(w.width) * w.height * 4) return false;
        auto &level = levels_.front();
        for (int row = 0; row < w.height; ++row) {
            for (int col = 0; col < w.width; ++col) {
                const auto offset = (std::size_t(row) * w.width + col) * 4;
                const auto *p = reinterpret_cast<const unsigned char *>(bytes + offset);
                const std::uint32_t bits = std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8)
                    | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
                const float depth = std::bit_cast<float>(bits);
                // Invalid samples are not dry cells. Reject the entire transfer.
                if (!std::isfinite(depth) || depth < 0) return false;
                level.depths[std::size_t(w.y + row) * level.columns + w.x + col] = depth;
            }
        }
        return true;
    }

    bool seal() {
        if (sealed_) return true;
        for (float value : levels_.front().depths)
            if (!std::isfinite(value) || value < 0) return false;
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
    bool sealed_ = false;
};
} // namespace Rainfall
