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
    const DepthGeometry nodes{4,3,8,51,.01,.01,true};
    const auto quads=nodes.displayQuads();
    if (!check(quads.columns==3 && quads.rows==2 && !quads.sample_centres &&
        quads.west==nodes.west+.005 && quads.north==nodes.north-.005,
        "quad boundaries at original source positions")) return 1;
    DepthRaster nodal(nodes);
    const auto source=bytes({0,0,0,2, 0,5,0,0, 0,0,0,0});
    if (!check(nodal.write({0,0,4,3},source.data(),source.size()) && nodal.seal(),
        "complete original node raster") ||
        !check(nodal.cornerMaximumDisplay() && nodal.geometry().columns==3 &&
        nodal.geometry().rows==2 && nodal.maximum()==5,
        "node result display uses actual native quads") ||
        !check(nodal.levels().front().depths==std::vector<float>{5,5,2,5,5,0},
        "local pond survives display, dry quad remains zero")) return 1;
    if (!check(nodal.hasNativeNodeDepths() &&
               nodal.nativeTriangleDepth(1,1)==5 &&
               nodal.nativeTriangleDepth(3,0)==2 &&
               nodal.nativeTriangleDepth(3,2)==0,
               "original DEM node depths preserved including outer edges") ||
        !check(nodal.nativeTriangleDepth(.25,.25)==0 &&
               nodal.nativeTriangleDepth(.75,.75)==2.5f &&
               nodal.nativeTriangleDepth(.5,.5)==0,
               "NE-SW diagonal separates wet and fully dry triangles") ||
        !check(nodal.nativeTriangleDepth(1,.5)==2.5f &&
               nodal.nativeTriangleDepth(-.01,1)==0 &&
               nodal.nativeTriangleDepth(3.01,1)==0 &&
               nodal.nativeTriangleDepth(1,std::numeric_limits<double>::quiet_NaN())==0,
               "continuous shared edge and strict domain") ||
        !check(detailAtScale(nodal,3600000) && !detailAtScale(nodal,256),
               "native-detail/overview scale transition")) return 1;
    // Exhaust all wet/dry corner patterns on the actual NE--SW triangles.
    // The smoother must preserve the support and bounds of each triangle,
    // yet alter the profile within it without touching the stored nodes.
    for (unsigned mask=0;mask<16;++mask) {
        const std::array<float,4> corners{
            mask&1 ? 2.f : 0.f, mask&2 ? 3.f : 0.f,
            mask&4 ? 5.f : 0.f, mask&8 ? 7.f : 0.f};
        const auto [nw,ne,sw,se]=corners;
        for (int j=0;j<=32;++j)
            for (int i=0;i<=32;++i) {
                const double u=i/32.0,v=j/32.0;
                const auto sample=smoothQuadSample(corners,u,v);
                const bool first=u+v<=1;
                const double linear=first ? (1-u-v)*nw+u*ne+v*sw
                                          : (u+v-1)*se+(1-v)*ne+(1-u)*sw;
                const float peak=first ? std::max({nw,ne,sw}) : std::max({ne,sw,se});
                const float minimum=first ? std::min({nw,ne,sw}) : std::min({ne,sw,se});
                if (!check(sample.depth>=minimum && sample.depth<=peak &&
                           sample.coverage>=0 && sample.coverage<=1 &&
                           ((sample.depth>0)==(linear>0)) && ((sample.coverage>0)==(linear>0)),
                           "smooth support and per-triangle bounds")) return 1;
            }
        if (!check(smoothQuadSample(corners,0,0).depth==nw &&
                   smoothQuadSample(corners,1,0).depth==ne &&
                   smoothQuadSample(corners,0,1).depth==sw &&
                   smoothQuadSample(corners,1,1).depth==se,
                   "all four source depths invariant")) return 1;
    }
    const auto smooth= smoothQuadSample({8,0,0,0},.375,.375);
    if (!check(smooth.depth>0 && smooth.depth<2 && smooth.coverage>0 && smooth.coverage<.25f,
               "rounded depth and feathered opacity near a dry edge") ||
        !check(nodal.smoothNativeTriangleSample(1,1).depth==5 &&
               nodal.smoothNativeTriangleSample(1,1).coverage==1 &&
               nodal.smoothNativeTriangleSample(-.001,1).coverage==0 &&
               nodal.smoothNativeTriangleSample(3.001,1).depth==0,
               "native lattice boundaries and original peak preserved")) return 1;
    for (int i=0;i<=32;++i) {
        const double t=i/32.0;
        const auto left=smoothQuadSample({2,3,5,0},1,t);
        const auto right=smoothQuadSample({3,6,0,8},0,t);
        const auto a=smoothTriangleSample({9,3,5},{0,t,1-t});
        const auto b=smoothTriangleSample({0,3,5},{0,t,1-t});
        if (!check(left.depth==right.depth && left.coverage==right.coverage &&
                   a.depth==b.depth && a.coverage==b.coverage,
                   "shared quad edges and original diagonal have identical smooth samples")) return 1;
    }
    const auto &ng=nodal.geometry();
    const double middle=(mercatorY(ng.north)+mercatorY(ng.north-ng.step_lat))*.5;
    if (!check(std::abs(nativeMercatorRow(ng,middle)-.5)<1e-10,
               "triangle row follows Mercator UV, not geographic latitude")) return 1;
    DepthRaster invalid(g);
    const auto nan = bytes({std::numeric_limits<float>::quiet_NaN()});
    const auto negative = bytes({-1});
    if (!check(!invalid.write({0,0,1,1}, nan.data(), nan.size()), "nonfinite rejected") ||
        !check(!invalid.write({0,0,1,1}, negative.data(), negative.size()), "negative rejected") ||
        !check(!invalid.write({0,0,1,1}, b.data(), 3), "truncated rejected") ||
        !check(!invalid.write({3,0,1,1}, b.data(), 4), "out of bounds rejected")) return 1;
    const DepthGeometry wide{1025, 720, 8, 51, .00001, .00001};
    // Overviews of results of any size.
    const DepthGeometry huge{100001, 50000, -10, 60, .0003, .0003, true};
    const int stride = overviewStride(huge);
    const DepthGeometry blocks = overviewGeometry(huge, stride);
    const DepthWindow last = sourceWindow(huge, {6666,3333,1,1}, stride);
    const DepthGeometry seam{1003, 1000, 180-1003*.001, 10, .001, .001, true};
    if (!check(stride==15 && blocks.columns==6667 && blocks.rows==3334 && !blocks.sample_centres &&
               blocks.valid() && overviewStride(blocks)==1, "overview size") ||
        !check(last.x==99990 && last.width==11 && last.y==49995 && last.height==5, "partial last block") ||
        !check(overviewGeometry(seam,4).columns==250 && overviewGeometry(seam,4).valid(),
               "blocks beyond the map are left out")) return 1;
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
    const auto grid=visibleGrid(g,view);
    if (!check(grid.valid() && grid.x0==0 && grid.x1==3 && grid.y0==0 && grid.y1==3 &&
               std::abs(grid.left-north.left)<1e-8 &&
               std::abs(grid.left+grid.dx-north.right)<1e-8,
               "engineering grid follows native heatmap edges")) return 1;
    const DepthView close{view.center_x,view.center_y,view.world_pixels,150,150};
    const auto clipped=visibleGrid(g,close);
    if (!check(clipped.valid() && clipped.x0>0 && clipped.x1<g.columns &&
               clipped.y0>0 && clipped.y1<g.rows, "engineering grid clips visible cell range")) return 1;
    const DepthView overview{view.center_x, view.center_y, 256, 600, 600};
    if (!check(visibleDepth(raster, overview).level==2, "subpixel max overview")) return 1;
    const DepthView away{0.1, 0.1, 3600000, 600, 600};
    if (!check(visibleDepth(raster, away).x1==0 && !visibleGrid(g,away).valid(), "offscreen grid culled")) return 1;
    const DepthGeometry east_edge{2, 1, 179.98, 1, .01, .01};
    DepthRaster wrapped(east_edge);
    const auto pair = bytes({1, 2});
    if (!wrapped.write({0,0,2,1}, pair.data(), pair.size()) || !wrapped.seal()) return 1;
    const DepthView dateline{0.00001, mercatorY(.995), 3600000, 600, 600};
    const auto near = visibleDepth(wrapped, dateline);
    if (!check(near.x1 == 2 && near.level==0, "nearest world copy across dateline") ||
        !check(cellRect(east_edge, dateline, near, 1, 1, 0).right < 300,
               "180 degree edge remains continuous")) return 1;
    // Large results: the finest blocks of which at most MaximumDrawnCells are in view.
    {
        const DepthGeometry field{600, 600, 8, 51, .0003, .0003};
        DepthRaster large(field);
        const std::vector<float> ones(512*512, 1.0f);
        for (int y=0; y<field.rows; y+=512)
            for (int x=0; x<field.columns; x+=512) {
                const auto w = nextWindow(field,x,y);
                if (!large.write(w, reinterpret_cast<const char *>(ones.data()),
                                 std::size_t(w.width)*w.height*sizeof(float))) return 1;
            }
        if (!large.seal()) return 1;
        const auto at = [&](double cellPixels) {
            return visibleDepth(large, {(8.09+180)/360, mercatorY(50.91),
                                        cellPixels*360/field.step_lon, 1600, 1000});
        };
        const auto whole = at(1.5), some = at(6), few = at(12);
        if (!check(whole.level==1 && whole.cells()>MaximumInterpolatedCells, "a level finer than with 16000 blocks") ||
            !check(some.level==0 && some.cells()>MaximumInterpolatedCells && some.cells()<=MaximumDrawnCells,
                   "native cells earlier") ||
            !check(few.level==0 && few.cells()<=MaximumInterpolatedCells, "interpolated close up")) return 1;
    }
    // The scenario runoff and terrain contributing-area products use f64le.
    const auto doubleBytes = [](std::initializer_list<double> values) {
        std::vector<char> result;
        for (double value : values) {
            const auto bits = std::bit_cast<std::uint64_t>(value);
            for (int i=0; i<8; ++i) result.push_back(char((bits >> (8*i)) & 255));
        }
        return result;
    };
    const auto volumes = doubleBytes({0, 123.25, 2.5, 4000000});
    for (auto metric : {RasterMetric::GeneratedRunoff, RasterMetric::ContributingArea}) {
        DepthRaster scalar({2,2,8,51,.01,.01});
        if (!check(!scalar.write({0,0,2,2},volumes.data(),volumes.size()-1,metric), "reject truncated f64") ||
            !check(scalar.write({0,0,2,2},volumes.data(),volumes.size(),metric) && scalar.seal(),
                   "decode f64le using same overview pyramid") ||
            !check(scalar.maximum()==4000000 && scalar.levels().front().at(1,0)==123.25f,
                   "physical scalar values preserved")) return 1;
    }
    for (auto metric : {RasterMetric::GeneratedRunoff, RasterMetric::ContributingArea}) {
        DepthRaster scalar({2,2,8,51,.01,.01,true});
        if (!check(scalar.write({0,0,2,2},volumes.data(),volumes.size(),metric) &&
                   scalar.seal(metric) && !scalar.hasNativeNodeDepths() &&
                   scalar.cornerMaximumDisplay() && scalar.maximum()==4000000,
                   "other metrics keep their existing conservative heatmap")) return 1;
    }
    DepthRaster invalid64({1,1,8,51,.01,.01});
    for (double value : {-1.0, std::numeric_limits<double>::infinity(),
                         std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::max(),
                         std::numeric_limits<double>::denorm_min()}) {
        const auto payload = doubleBytes({value});
        if (!check(!invalid64.write({0,0,1,1},payload.data(),payload.size(),RasterMetric::GeneratedRunoff),
                   "reject invalid/unrepresentable f64")) return 1;
    }
    for (auto metric : {RasterMetric::StandingDepth,RasterMetric::GeneratedRunoff,RasterMetric::ContributingArea}) {
        const double maximum=1000000;
        if (!check(normalizedRasterValue(metric,0,maximum)==0 &&
                   normalizedRasterValue(metric,maximum,maximum)==1 &&
                   std::abs(normalizedRasterValue(metric,rasterMidpoint(metric,maximum),maximum)-.5)<1e-12,
                   "legend and ramp agree at midpoint and endpoints")) return 1;
    }
    if (!check(normalizedRasterValue(RasterMetric::ContributingArea,1000,1000000)>.49,
               "log scale reveals smaller tributaries")) return 1;
    std::puts("Rainfall scalar raster and view passed.");
}
