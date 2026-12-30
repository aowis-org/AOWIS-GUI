#pragma once
#include "drainage/rainfall_result_tools.h"
#include "drainage/rainfall_selection_overlay.h"
#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_waterway_arrows.h"
#include "map/render/map_flow_chevron.h"
#include <QRectF>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <vector>

namespace RainfallDirectionOverlay
{
inline RainfallArea::Point center(const Rainfall::DepthGeometry &g, Rainfall::Cell c) {
    return {g.west+(c.x+.5)*g.step_lon,g.north-(c.y+.5)*g.step_lat};
}
// Pixels between the sampled cells: at least this and less than twice as much.
inline constexpr double SamplePixels=33.0;
inline constexpr double ScreenDistancePixels=26.0;
// A power of two, so that zooming only adds cells to the sample or removes some.
inline int sampleStride(double cell_pixels, int cells) {
    int stride=1;
    while (stride<cells && stride<=std::numeric_limits<int>::max()/2 && stride*cell_pixels<SamplePixels) stride*=2;
    return stride;
}
inline std::int64_t firstSample(int from, int stride) {
    return (std::int64_t(from)+stride-1)/stride*stride;
}
// Cells whose directions are shown: around the camera, or in the whole grid.
inline std::vector<Rainfall::Cell> sampledCells(const Rainfall::DepthGeometry &g,
                                                const MapBgfx2d::Camera *camera, bool globe)
{
    int x0=0,y0=0,x1=g.columns,y1=g.rows;
    int strideX=1,strideY=1;
    // For the limit below; must not depend on where the map is.
    double candidates=double(g.columns)*g.rows;
    if (camera) {
        const double scale=camera->world_pixels;
        if (!(scale>0) || !std::isfinite(scale)) return {};
        const double west=(g.west+180)/360;
        const double shift=std::round(camera->center.x-west-g.columns*g.step_lon/720);
        const double left=camera->center.x-camera->viewport_width/(2*scale);
        const double right=camera->center.x+camera->viewport_width/(2*scale);
        const double dx=g.step_lon/360;
        x0=int(std::floor(std::clamp((left-west-shift)/dx,0.0,double(g.columns))));
        x1=int(std::ceil(std::clamp((right-west-shift)/dx,0.0,double(g.columns))));
        const auto top=Rainfall::latitudeAtY(camera->center.y-camera->viewport_height/(2*scale));
        const auto bottom=Rainfall::latitudeAtY(camera->center.y+camera->viewport_height/(2*scale));
        y0=int(std::floor(std::clamp((g.north-top)/g.step_lat,0.0,double(g.rows))));
        y1=int(std::ceil(std::clamp((g.north-bottom)/g.step_lat,0.0,double(g.rows))));
        const double dy=std::abs(Rainfall::mercatorY(g.north-g.step_lat)-Rainfall::mercatorY(g.north));
        strideX=sampleStride(dx*scale,g.columns);
        strideY=sampleStride(dy*scale,g.rows);
        candidates=std::min(candidates,camera->viewport_width/(dx*scale)*(camera->viewport_height/(dy*scale)));
    }
    // A sparse sample of the actual D8 links; don't average directions
    // or imply velocity. On a globe bound candidate projection work.
    while (globe && candidates/strideX/strideY>3500 && (strideX<g.columns || strideY<g.rows)) {
        strideX=std::min(strideX,std::numeric_limits<int>::max()/2)*2;
        strideY=std::min(strideY,std::numeric_limits<int>::max()/2)*2;
    }
    // Multiples of the stride, so that panning does not choose other cells.
    std::vector<Rainfall::Cell> cells;
    for (std::int64_t y=firstSample(y0,strideY);y<y1;y+=strideY)
        for (std::int64_t x=firstSample(x0,strideX);x<x1;x+=strideX)
            cells.push_back({int(x),int(y)});
    // Where the globe has no room for all of them, those of a coarser
    // sample stay, wherever the sample begins.
    if (globe) {
        const auto rank=[&](const Rainfall::Cell &cell) {
            return std::countr_zero(unsigned(cell.x/strideX) | unsigned(cell.y/strideY));
        };
        std::stable_sort(cells.begin(),cells.end(),[&](const Rainfall::Cell &a,const Rainfall::Cell &b) {
            return rank(a)>rank(b);
        });
    }
    return cells;
}
inline void draw(MapBgfxHudCanvas *canvas, const RainfallResultTools &tools,
                 bool arrows, const QSizeF &viewport, const RainfallSelectionOverlay::Project &project,
                 const MapBgfx2d::Camera *camera=nullptr, bool globe=false)
{
    const Rainfall::DepthGeometry g=tools.directionGrid();
    const QRectF screen(QPointF(0,0),viewport);
    if (!g.valid() || viewport.isEmpty()) return;
    if (arrows && tools.directionsReady()) {
        // Only the globe can push the arrows of one sample together.
        SpacedPoints spaced(ScreenDistancePixels);
        // Globe: inspect a denser neighbourhood around the orbit target,
        // then sample the whole domain for distant visible terrain.
        for (int pass=0;pass<(globe && camera ? 2 : 1);++pass) {
            for (const Rainfall::Cell &cell : sampledCells(g,pass==0 ? camera : nullptr,globe)) {
                const auto code=tools.directions()[std::size_t(cell.y)*g.columns+cell.x];
                if (!code || code>8) continue;
                const auto offset=Rainfall::D8Offsets[code-1];
                QPointF p,q;
                if (!project(center(g,cell),&p) || !screen.contains(p) ||
                    !project(center(g,{cell.x+offset.x,cell.y+offset.y}),&q)) continue;
                const auto delta=q-p;
                const double length=std::hypot(delta.x(),delta.y());
                if (!std::isfinite(length) || length<.001) continue;
                if (globe && !spaced.add(p)) continue;
                // Hidden by the mountains and vehicles in front.
                if (globe) canvas->beginGroundMark(center(g,cell).longitude,center(g,cell).latitude);
                const QPointF d=delta/length, n(-d.y(),d.x());
                const double size=MapFlowChevron::DefaultLengthPixels;
                const auto chevron=MapFlowChevron::shape(p,d,n,size);
                const double stroke=MapFlowChevron::strokeWidthPixels(size);
                // Same pipe chevron. An outline preserves contrast over imagery
                // and arbitrary heatmap colours rather than a single pipe fill.
                for (auto style : {std::pair<double,quint32>{stroke+2,0xff000000}, {stroke,0xffffffff}}) {
                    canvas->line(chevron.tail_first.x(),chevron.tail_first.y(),chevron.tip.x(),chevron.tip.y(),
                                 style.first,style.second);
                    canvas->line(chevron.tail_second.x(),chevron.tail_second.y(),chevron.tip.x(),chevron.tip.y(),
                                 style.first,style.second);
                }
            }
        }
        canvas->endGroundMark();
    }
    if (tools.selected) {
        QPointF p;
        if (project(center(tools.geometry(),*tools.selected),&p) && screen.contains(p)) {
            canvas->fillCircle(p.x(),p.y(),7,0xff14212c);
            canvas->fillCircle(p.x(),p.y(),4.5,0xffffd45a);
        }
    }
}
}
