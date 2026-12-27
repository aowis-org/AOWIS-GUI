#include "drainage/rainfall_depth_raster.h"
#include "drainage/rainfall_depth_view.h"
#include <cstdio>

namespace {
std::vector<char> bytes(std::initializer_list<float> values)
{
    std::vector<char> result;
    for (float value : values) {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        for (int i=0; i<4; ++i) result.push_back(char((bits >> (8*i)) & 255));
    }
    return result;
}
bool check(bool good, const char *description)
{
    if (!good) std::fprintf(stderr, "FAILED: %s\n", description);
    return good;
}
}
int main()
{
    using namespace Rainfall;
    const DepthGeometry g{3, 3, 8, 51, .01, .01};
    DepthRaster raster(g);
    auto a = bytes({0, 1, 2, 0, 0, 3});
    auto b = bytes({4, 0, 5});
    if (!check(raster.write({0,0,3,2}, a.data(), a.size()), "little endian rows") ||
        !check(!raster.seal(), "partial result not published") ||
        !check(raster.write({0,2,3,1}, b.data(), b.size()) && raster.seal(), "complete result") ||
        !check(raster.maximum() == 5 && raster.levels().size() == 3, "global maximum") ||
        !check(raster.levels()[0].at(0,0)==0 && raster.levels()[0].at(2,1)==3 &&
               raster.levels()[1].at(0,0)==1 && raster.levels()[1].at(1,0)==3 &&
               raster.levels()[1].at(0,1)==4 && raster.levels()[1].at(1,1)==5, "odd-sized exact block maxima") ||
        !check(!raster.write({0,0,3,1}, b.data(), b.size()), "immutable after seal")) return 1;
    DepthRaster invalid(g);
    const auto nan = bytes({std::numeric_limits<float>::quiet_NaN()});
    const auto negative = bytes({-1});
    if (!check(!invalid.write({0,0,1,1}, nan.data(), nan.size()), "nonfinite rejected") ||
        !check(!invalid.write({0,0,1,1}, negative.data(), negative.size()), "negative rejected") ||
        !check(!invalid.write({0,0,1,1}, b.data(), 3), "truncated rejected") ||
        !check(!invalid.write({3,0,1,1}, b.data(), 4), "out of bounds rejected")) return 1;
    const DepthGeometry wide{1025, 720, 8, 51, .00001, .00001};
    const auto edge = nextWindow(wide,1024,512);
    if (!check(edge.width==1 && edge.height==208, "edge transport window")) return 1;

    const DepthView view{(8.015+180)/360, mercatorY(50.985), 3600000, 600, 600};
    const auto visible = visibleDepth(raster, view);
    const auto north = cellRect(g, view, visible, 1, 0, 0);
    const auto south = cellRect(g, view, visible, 1, 0, 1);
    if (!check(visible.level==0 && visible.x0==0 && visible.x1==3 && visible.y0==0 && visible.y1==3,
               "native cells at close zoom") ||
        !check(north.top < north.bottom && north.bottom == south.top &&
               std::abs(north.right-north.left-100.0)<1e-6, "north-up cell footprints")) return 1;
    const DepthView overview{view.center_x, view.center_y, 256, 600, 600};
    if (!check(visibleDepth(raster, overview).level==2, "subpixel max overview")) return 1;
    const DepthView away{0.1, 0.1, 3600000, 600, 600};
    if (!check(visibleDepth(raster, away).x1==0, "offscreen grid culled")) return 1;
    const DepthGeometry east_edge{2, 1, 179.98, 1, .01, .01};
    DepthRaster wrapped(east_edge);
    const auto pair = bytes({1, 2});
    if (!wrapped.write({0,0,2,1}, pair.data(), pair.size()) || !wrapped.seal()) return 1;
    const DepthView dateline{0.00001, mercatorY(.995), 3600000, 600, 600};
    const auto near = visibleDepth(wrapped, dateline);
    if (!check(near.x1 == 2 && near.level==0, "nearest world copy across dateline") ||
        !check(cellRect(east_edge, dateline, near, 1, 1, 0).right < 300,
               "180 degree edge remains continuous")) return 1;
    std::puts("Rainfall depth raster and view passed.");
}
