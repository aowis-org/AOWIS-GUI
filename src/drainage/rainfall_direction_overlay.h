#pragma once
#include "drainage/rainfall_result_tools.h"
#include "drainage/rainfall_selection_overlay.h"
#include "drainage/rainfall_depth_view.h"
#include "map/render/map_flow_chevron.h"
#include <QRectF>

namespace RainfallDirectionOverlay
{
inline RainfallArea::Point center(const Rainfall::DepthGeometry &g, Rainfall::Cell c) {
    return {g.west+(c.x+.5)*g.step_lon,g.north-(c.y+.5)*g.step_lat};
}
inline void draw(MapBgfxHudCanvas *canvas, const RainfallResultTools &tools,
                 bool arrows, const QSizeF &viewport, const RainfallSelectionOverlay::Project &project,
                 const MapBgfx2d::Camera *camera=nullptr, bool globe=false)
{
    const Rainfall::DepthGeometry g=tools.directionGrid();
    const QRectF screen(QPointF(0,0),viewport);
    if (!g.valid() || viewport.isEmpty()) return;
    if (arrows && tools.directionsReady()) {
        const int slotsX=std::max(1,int(std::ceil(viewport.width()/30)));
        const int slotsY=std::max(1,int(std::ceil(viewport.height()/30)));
        std::vector<bool> used(std::size_t(slotsX)*slotsY,false);
        // Globe: inspect a denser neighbourhood around the orbit target,
        // then sample the whole domain for distant visible terrain.
        for (int pass=0;pass<(globe && camera ? 2 : 1);++pass) {
            int x0=0,y0=0,x1=g.columns,y1=g.rows;
            int stride=1;
            if (camera && pass==0) {
                const double scale=camera->world_pixels;
                if (!(scale>0) || !std::isfinite(scale)) return;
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
                const double tilePx=std::max(dx*scale, std::abs(Rainfall::mercatorY(g.north-g.step_lat)-Rainfall::mercatorY(g.north))*scale);
                stride=int(std::clamp(std::ceil(33/std::max(tilePx,1e-12)),1.0,double(std::max(g.columns,g.rows))));
            }
            // A sparse sample of the actual D8 links; don't average directions
            // or imply velocity. On a globe bound candidate projection work.
            while (std::ceil(double(x1-x0)/stride)*std::ceil(double(y1-y0)/stride)>3500)
                stride=std::min<std::int64_t>(std::int64_t(stride)*2,std::numeric_limits<int>::max());
            for (std::int64_t y=y0;y<y1;y+=stride) for (std::int64_t x=x0;x<x1;x+=stride) {
                const auto code=tools.directions()[std::size_t(y)*g.columns+x];
                if (!code || code>8) continue;
                const auto offset=Rainfall::D8Offsets[code-1];
                QPointF p,q;
                if (!project(center(g,{int(x),int(y)}),&p) || !screen.contains(p) ||
                    !project(center(g,{int(x)+offset.x,int(y)+offset.y}),&q)) continue;
                const auto delta=q-p;
                const double length=std::hypot(delta.x(),delta.y());
                if (!std::isfinite(length) || length<.001) continue;
                const auto slot=std::size_t(std::clamp(int(p.y()/30),0,slotsY-1))*slotsX+
                    std::clamp(int(p.x()/30),0,slotsX-1);
                if (used[slot]) continue;
                used[slot]=true;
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
