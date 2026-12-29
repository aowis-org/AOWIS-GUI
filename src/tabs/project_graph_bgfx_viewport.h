#pragma once

#include "map/bgfx/bgfx_canvas_view.h"
#include "tabs/project_graph_bgfx_scene.h"

#include <QObject>
#include <QPointer>
#include <QSizeF>

class ProjectRevisionGraph;
class QWidget;

// Hosts Render's BgfxCanvasView for the Projects graph (Linux X11/Wayland
// builds only): embeds its native window over the graph, forwards its input
// and builds the graph's draw lists. The graph widget owns camera,
// navigation, layout, picking and events, and paints itself with QPainter
// whenever active() is false. Device, swapchain and GPU work is all in Render.
class ProjectGraphBgfxViewport final : public QObject, private BgfxCanvasViewHost
{
public:
    explicit ProjectGraphBgfxViewport(ProjectRevisionGraph *graph);
    ~ProjectGraphBgfxViewport() override;

    bool active() const { return this->canvas.active(); }
    void onShown();
    void onHidden();
    void resize();
    void requestRedraw();
    void invalidateScene();

protected:
    // The container's events (the canvas filters its own window).
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool canvasVisible() const override;
    QSizeF canvasLogicalSize() const override;
    int canvasAntialiasingSamples() const override;
    void canvasShowWindow(bool show) override;
    bool buildCanvas(const Frame &frame) override;
    void canvasInputEvent(QEvent *event) override;

    ProjectRevisionGraph *graph = nullptr;
    QPointer<QWidget> container;
    ProjectGraphBgfxScene::Index scene_index;
    bool scene_dirty = true;
    BgfxCanvasView canvas;
};
