#pragma once

#include "drainage/rainfall_depth_view.h"
#include "drainage/rainfall_selection_overlay.h"
#include <optional>
#include <vector>

namespace RainfallGridOverlay
{
// Distinct from the white render wireframe and blue rainfall outline.
inline constexpr quint32 color=0xccffd45a;
inline constexpr double minimumSpacing=7.0;

inline Rainfall::DepthView view(const MapBgfx2d::Camera &c, const QSizeF &viewport)
{
    return {c.center.x,c.center.y,c.world_pixels,viewport.width(),viewport.height()};
}

inline void draw2d(MapBgfxHudCanvas *canvas, const Rainfall::DepthGeometry &source,
                   const MapBgfx2d::Camera &camera, const QSizeF &viewport)
{
    const auto g=source.displayQuads();
    const auto v=view(camera,viewport);
    const auto grid=Rainfall::visibleGrid(g,v);
    if (!canvas || !grid.valid() || grid.dx<minimumSpacing) return;
    const double latitude=g.north-(grid.y0+grid.y1)*.5*g.step_lat;
    const double dy=Rainfall::screenY(v,latitude-g.step_lat*.5)-
                    Rainfall::screenY(v,latitude+g.step_lat*.5);
    if (dy<minimumSpacing) return;
    const double x0=std::clamp(grid.left+grid.x0*grid.dx,0.0,v.width);
    const double x1=std::clamp(grid.left+grid.x1*grid.dx,0.0,v.width);
    const double y0=std::clamp(Rainfall::screenY(v,g.north-grid.y0*g.step_lat),0.0,v.height);
    const double y1=std::clamp(Rainfall::screenY(v,g.north-grid.y1*g.step_lat),0.0,v.height);
    // Exact edges, never an overview raster's block boundaries.
    for (std::int64_t x=int(std::ceil(grid.x0));x<=int(std::floor(grid.x1));++x) {
        const double px=grid.left+x*grid.dx;
        canvas->line(px,y0,px,y1,1.0,color);
    }
    for (std::int64_t y=int(std::ceil(grid.y0));y<=int(std::floor(grid.y1));++y) {
        const double py=Rainfall::screenY(v,g.north-y*g.step_lat);
        canvas->line(x0,py,x1,py,1.0,color);
    }
}

// At engineering zoom project original cell corners onto the live globe
// terrain. Only the neighbourhood near the camera is considered, exactly as
// for the existing flow chevrons. Do not invent a coarser simulation grid.
inline void drawGlobe(MapBgfxHudCanvas *canvas, const Rainfall::DepthGeometry &source,
                      const MapBgfx2d::Camera &vicinity, const QSizeF &viewport,
                      const RainfallSelectionOverlay::Project &project)
{
    const auto g=source.displayQuads();
    // The vicinity camera deliberately covers a larger area than the
    // actual viewport; use that area for candidates and the viewport for clipping.
    const auto grid=Rainfall::visibleGrid(g,view(vicinity,
        QSizeF(vicinity.viewport_width,vicinity.viewport_height)));
    if (!canvas || !grid.valid() || grid.dx<3.0) return;
    const int x0=int(std::floor(grid.x0)), x1=int(std::ceil(grid.x1));
    const int y0=int(std::floor(grid.y0)), y1=int(std::ceil(grid.y1));
    // Bound projection work; real cells are only drawn at useful detail.
    if ((std::int64_t(x1)-x0+1)*(std::int64_t(y1)-y0+1)>16000) return;
    using Point=std::optional<QPointF>;
    std::vector<Point> previous(std::size_t(x1-x0)+1), current(previous.size());
    const auto edge=[&](const Point &a,const Point &b) {
        if (!a || !b) return;
        QPointF p=*a,q=*b;
        const double length=std::hypot(q.x()-p.x(),q.y()-p.y());
        if (!std::isfinite(length) || length<minimumSpacing ||
            !RainfallSelectionOverlay::clip(p,q,viewport)) return;
        canvas->line(p.x(),p.y(),q.x(),q.y(),1.0,color);
    };
    for (std::int64_t y=y0;y<=y1;++y) {
        for (std::int64_t x=x0;x<=x1;++x) {
            QPointF p;
            const auto i=std::size_t(x-x0);
            current[i]=project({g.west+x*g.step_lon,g.north-y*g.step_lat},&p)
                ? Point(p) : std::nullopt;
            if (i>0) edge(current[i-1],current[i]);
            if (y>y0) edge(previous[i],current[i]);
        }
        previous.swap(current);
    }
}
}
