#include "drainage/rainfall_depth_tile.h"
#include <cstdio>

using namespace Rainfall;
static DepthRaster makeRaster(DepthGeometry g, const std::vector<float> &values)
{
    DepthRaster raster(g);
    std::vector<char> bytes;
    for (float value : values) {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        for (int i=0;i<4;++i) bytes.push_back(char((bits >> (8*i)) & 255));
    }
    if (!raster.write({0,0,g.columns,g.rows}, bytes.data(), bytes.size()) || !raster.seal())
        throw std::runtime_error("test raster");
    return raster;
}
static bool check(bool good, const char *description)
{
    if (!good) std::fprintf(stderr, "FAILED: %s\n", description);
    return good;
}
int main()
{
    const auto raster = makeRaster({3,3,-.03,.03,.02,.02}, {1,0,2,0,9,0,3,0,4});
    // The equator and Greenwich split four neighbouring tiles. Each wet
    // corner should be in the correct north-up quadrant; the centre crosses
    // the tile boundaries and must survive at every zoom.
    auto nw = depthTile(raster, 1, 0, 0);
    auto ne = depthTile(raster, 1, 1, 0);
    auto sw = depthTile(raster, 1, 0, 1);
    auto se = depthTile(raster, 1, 1, 1);
    if (!check(!nw.empty() && !ne.empty() && !sw.empty() && !se.empty(), "tile seams retain wet cells") ||
        !check(nw.back()==9 && ne[255*256]==9 && sw[255]==9 && se.front()==9, "four quadrant seam maxima") ||
        !check(nw.front()==0 && ne.front()==0 && sw.back()==0 && se.back()==0, "dry texels transparent") ||
        !check(depthTile(raster, 5, 0, 0).empty(), "outside tile") ||
        !check(depthTile(raster, 1, 2, 0).empty(), "invalid tile") ||
        !check(depthTile(makeRaster({1,1,0,1,.1,.1},{0}),0,0,0).empty(), "dry raster")) return 1;

    // Compare every query against the native source, including irregular
    // pyramid dimensions and partially covered coarse blocks.
    std::vector<float> raw(13*7);
    for (std::size_t n=0;n<raw.size();++n) raw[n] = float((n*17)%19);
    const auto odd = makeRaster({13,7,10,50,.001,.001},raw);
    for (int y0=0;y0<7;++y0) for(int y1=y0+1;y1<=7;++y1)
        for(int x0=0;x0<13;++x0) for(int x1=x0+1;x1<=13;++x1) {
            float expected=0;
            for(int y=y0;y<y1;++y) for(int x=x0;x<x1;++x) expected=std::max(expected,raw[y*13+x]);
            if (!check(Detail::pixelMaximum(odd.levels(),{x0,x1},{y0,y1})==expected,
                       "exact maximum of arbitrary cell rectangle")) return 1;
        }
    // Deep zoom: distinguish north and south, and wet from dry rather than
    // colouring the entire source extent as one overview block.
    const auto visible = makeRaster({2,2,0,.02,.01,.01},{1,0,2,3});
    const int z=12, tileX=2048, tileY=2047;
    const auto high = depthTile(visible,z,tileX,tileY);
    auto sample = [&](double longitude,double latitude) {
        const int col=int(((longitude+180)/360*(1<<z)-tileX)*256);
        const int row=int((mercatorY(latitude)*(1<<z)-tileY)*256);
        return high.at(row*256+col);
    };
    if (!check(!high.empty(), "deep tile") ||
        !check(sample(.005,.015)==1 && sample(.015,.015)==0 &&
               sample(.005,.005)==2 && sample(.015,.005)==3,"north-up native depths")) return 1;
    // A single wet NW vertex affects only the triangle NW-SW-NE;
    // the opposite triangle remains dry at detailed zoom. At overview
    // the same pond survives as the original conservative maximum.
    const auto node=makeRaster({2,2,-.005,.025,.01,.01,true},{8,0,0,0});
    const auto detail=depthTile(node,z,tileX,tileY);
    auto nodeSample = [&](double longitude,double latitude) {
        const int col=int(((longitude+180)/360*(1<<z)-tileX)*256);
        const int row=int((mercatorY(latitude)*(1<<z)-tileY)*256);
        return detail.at(row*256+col);
    };
    if (!check(!detail.empty() &&
               nodeSample(.0025,.0175)>3 && nodeSample(.0025,.0175)<5 &&
               nodeSample(.0075,.0125)==0 &&
               nodeSample(.015,.015)==0,
               "native triangle interpolation, dry opposite triangle and outside extent")) return 1;
    const auto coarse=depthTile(node,1,1,0);
    if (!check(!coarse.empty() && *std::max_element(coarse.begin(),coarse.end())==8,
               "overview preserves original node peak")) return 1;
    std::vector<float> coverage;
    const auto smoothDetail=depthTile(node,z,tileX,tileY,DepthDisplayMode::Smooth,&coverage);
    if (!check(smoothDetail.size()==detail.size() && coverage.size()==detail.size(),
               "smooth detail and opacity use the same tile geometry")) return 1;
    bool faded=false, shaped=false;
    for (std::size_t i=0;i<detail.size();++i) {
        if (!check(smoothDetail[i]>=0 && smoothDetail[i]<=8 &&
                   coverage[i]>=0 && coverage[i]<=1 &&
                   ((smoothDetail[i]>0)==(detail[i]>0)) &&
                   ((coverage[i]>0)==(detail[i]>0)),
                   "no new wet texels, overshoot, or opacity outside support")) return 1;
        faded |= coverage[i]>0 && coverage[i]<1;
        shaped |= std::abs(smoothDetail[i]-detail[i])>.001f;
    }
    if (!check(faded && shaped,"smooth mode changes visual shape and fades edges") ||
        !check(depthTile(node,1,1,0,DepthDisplayMode::Smooth,&coverage)==coarse && coverage.empty(),
               "overview stays identical, even in smooth mode") ||
        !check(depthTile(visible,z,tileX,tileY,DepthDisplayMode::Smooth,&coverage)==high && coverage.empty(),
               "legacy cell geometry remains unchanged") ||
        !check(depthTile(node,z,0,0,DepthDisplayMode::Smooth,&coverage).empty() && coverage.empty(),
               "outside tile never leaves stale coverage")) return 1;
    // For a wet diagonal endpoint, both triangles must remain continuous.
    const auto diagonal=makeRaster({2,2,-.005,.025,.01,.01,true},{0,8,0,0});
    if (!check(diagonal.nativeTriangleDepth(.5,.5)==4 &&
               std::abs(diagonal.nativeTriangleDepth(.5,.50001)-4)<.001,
               "shared diagonal continuous from both sides")) return 1;
    const auto edge = makeRaster({1,1,179.99,1,.01,.01},{8});
    if (!check(!depthTile(edge,1,1,0).empty() && depthTile(edge,1,0,0).empty(),"dateline edge not duplicated")) return 1;
    std::puts("Rainfall depth tile sampling passed.");
}
