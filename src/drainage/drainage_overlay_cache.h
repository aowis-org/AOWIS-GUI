#pragma once

#include "map/bgfx/map_bgfx_2d_projection.h"
#include "map/bgfx/map_bgfx_hud_canvas.h"
#include "map/bgfx/map_bgfx_pan_reuse.h"

#include <QPointF>
#include <QSizeF>
#include <QtGlobal>

// The drawing of the drainage modes on the 2D map. While the map is only
// panned, the last drawing is moved along instead of being made again; to that
// end it is made somewhat larger than the screen (MapBgfxPanReuse).
class DrainageOverlayCache
{
public:
    // Something else is to be drawn, not only the same at another place.
    void invalidate() { this->current = false; }

    // Fills the canvas for this frame and returns how far it has to be moved.
    // build(canvas, camera, viewport) draws everything that is fixed to the map.
    // The atlas generation is that of the text cache the canvas is drawn with.
    template <typename Build>
    QPointF draw(MapBgfxHudCanvas *canvas, const MapBgfx2d::Camera &camera, const QSizeF &viewport,
                 double device_pixel_ratio, quint64 atlas_generation, Build build)
    {
        QPointF offset;
        if (!this->current || this->generation != atlas_generation
            || !this->pan.reuse(camera, viewport, device_pixel_ratio, &offset))
        {
            const bool larger = this->overflow_world_pixels != camera.world_pixels;
            MapBgfxPanReuse::Build frame = this->pan.begin(camera, viewport, device_pixel_ratio, larger);
            this->drawing.clear();
            build(&this->drawing, frame.camera, frame.viewport);
            if (this->drawing.overflowed() && frame.margin > 0.0)
            {
                // Too much for one frame: only the screen, as long as the zoom stays.
                this->overflow_world_pixels = camera.world_pixels;
                frame = this->pan.begin(camera, viewport, device_pixel_ratio, false);
                this->drawing.clear();
                build(&this->drawing, frame.camera, frame.viewport);
            }
            this->current = true;
            this->generation = atlas_generation;
            offset = frame.offset;
        }
        // Shares the vertices unless something is added to them.
        *canvas = this->drawing;
        return offset;
    }

private:
    MapBgfxHudCanvas drawing;
    MapBgfxPanReuse pan;
    bool current = false;
    quint64 generation = 0;
    double overflow_world_pixels = 0.0;
};
