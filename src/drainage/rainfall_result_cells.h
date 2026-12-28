#pragma once
#include "drainage/rainfall_depth_raster.h"
#include <array>
#include <optional>

namespace Rainfall
{
struct Cell { int x = 0, y = 0; };
inline std::optional<Cell> cellAt(const DepthGeometry &g, double lon, double lat)
{
    if (!g.valid() || !std::isfinite(lon) || !std::isfinite(lat) ||
        lon < g.west || lon >= g.east() || lat > g.north || lat <= g.south()) return {};
    return Cell{std::clamp(int((lon-g.west)/g.step_lon),0,g.columns-1),
                std::clamp(int((g.north-lat)/g.step_lat),0,g.rows-1)};
}
// The cell whose value stands for a block when a window is read with a stride.
inline Cell middleCell(const DepthWindow &cells, int column, int row, int stride)
{
    const auto middle = [stride](int start, int extent, int index) {
        const int first = start + index*stride;
        return (first + std::min(first+stride, start+extent)) / 2;
    };
    return {middle(cells.x,cells.width,column), middle(cells.y,cells.height,row)};
}
inline constexpr std::array<Cell,8> D8Offsets{{{0,-1},{1,-1},{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1}}};
inline std::uint64_t readLittleEndian(const char *p, int count)
{
    std::uint64_t bits=0;
    for (int i=0;i<count;++i) bits |= std::uint64_t(static_cast<unsigned char>(p[i])) << (8*i);
    return bits;
}
// The server returns a signed global row-major downstream index. -1 means
// no downstream link (outlet, sink or missing DEM), not a direction.
inline std::optional<std::uint8_t> direction(const DepthGeometry &g, Cell from, const char *bytes)
{
    if (!g.valid() || from.x < 0 || from.y < 0 || from.x >= g.columns || from.y >= g.rows) return {};
    const auto index = std::bit_cast<std::int64_t>(readLittleEndian(bytes,8));
    if (index == -1) return std::uint8_t(0);
    if (index < 0 || index >= std::int64_t(g.columns)*g.rows) return {};
    const Cell to{int(index%g.columns),int(index/g.columns)};
    for (std::size_t n=0;n<D8Offsets.size();++n)
        if (to.x-from.x==D8Offsets[n].x && to.y-from.y==D8Offsets[n].y) return std::uint8_t(n+1);
    return {};
}
inline std::optional<double> scalarSample(const char *bytes, int size, bool allow_negative = false)
{
    if (size != 4 && size != 8) return {};
    const auto bits = readLittleEndian(bytes,size);
    const double value = size==4 ? double(std::bit_cast<float>(std::uint32_t(bits))) : std::bit_cast<double>(bits);
    return std::isfinite(value) && (allow_negative || value>=0) ? std::optional<double>(value) : std::nullopt;
}
}
