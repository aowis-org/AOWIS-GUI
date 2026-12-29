#include "tabs/project_graph_bgfx_viewport.h"

#include "config/gui_configuration.h"
#include "tabs/project_revision_graph.h"

#include <QCoreApplication>
#include <QEvent>
#include <QWidget>
#include <QWindow>

namespace
{
constexpr std::uint32_t kBackgroundColor = 0x121820ffu;
}

ProjectGraphBgfxViewport::ProjectGraphBgfxViewport(ProjectRevisionGraph *graph)
    : QObject(graph), graph(graph), canvas(this, QStringLiteral("AOWIS Projects bgfx viewport"))
{
    this->canvas.setClearColor(kBackgroundColor);
}

ProjectGraphBgfxViewport::~ProjectGraphBgfxViewport()
{
    if (this->container != nullptr)
        this->container->removeEventFilter(this);
}

void ProjectGraphBgfxViewport::onShown()
{
    this->canvas.show();
}

void ProjectGraphBgfxViewport::onHidden()
{
    this->canvas.hide();
}

void ProjectGraphBgfxViewport::resize()
{
    if (this->container != nullptr)
        this->container->setGeometry(this->graph->rect());
    requestRedraw();
}

void ProjectGraphBgfxViewport::requestRedraw()
{
    this->canvas.requestRedraw();
}

void ProjectGraphBgfxViewport::invalidateScene()
{
    // Graph rebuilds (including fold/unfold or orientation changes) are the
    // only source of scene-index invalidation. Camera motion reuses it.
    this->scene_index.clear();
    this->scene_dirty = true;
    requestRedraw();
}

bool ProjectGraphBgfxViewport::canvasVisible() const
{
    return this->graph->isVisible();
}

QSizeF ProjectGraphBgfxViewport::canvasLogicalSize() const
{
    return QSizeF(this->graph->size());
}

int ProjectGraphBgfxViewport::canvasAntialiasingSamples() const
{
    return guiConfiguration().map_performance.antialiasing_samples;
}

void ProjectGraphBgfxViewport::canvasShowWindow(bool show)
{
    if (!show)
    {
        if (this->container != nullptr)
            this->container->hide();
        this->graph->update(); // painted by QPainter again
        return;
    }
    if (this->container == nullptr)
    {
        // The container owns the canvas window from here on.
        this->container = QWidget::createWindowContainer(this->canvas.window(), this->graph);
        this->container->setObjectName(QStringLiteral("projectGraphBgfxContainer"));
        this->container->setFocusPolicy(Qt::NoFocus);
        // Qt may send the first click to the container while activating its
        // embedded native QWindow. Forward that press too, so the graph can
        // select on the very first interaction instead of requiring another.
        this->container->installEventFilter(this);
        this->container->setGeometry(this->graph->rect());
    }
    this->container->show();
}

bool ProjectGraphBgfxViewport::buildCanvas(const Frame &frame)
{
    ProjectGraphBgfxScene::View view;
    view.offset = this->graph->offset;
    view.viewport = QRectF(QPointF(0, 0), canvasLogicalSize());
    view.zoom = this->graph->zoom;
    view.top_down = this->graph->top_down;
    view.selection_id = this->graph->selected_revision;
    view.palette = this->graph->palette();
    view.font = this->graph->font();
    if (this->scene_dirty)
    {
        QVector<ProjectGraphBgfxScene::Fold> folds;
        folds.reserve(this->graph->omissions.size());
        for (const ProjectRevisionGraph::Omission &omission : this->graph->omissions)
            folds.append({omission.visible_parent_id, omission.visible_child_id,
                          omission.position, omission.revision_count});
        this->scene_index.rebuild(this->graph->nodes, folds, this->graph->top_down);
        this->scene_dirty = false;
    }
    ProjectGraphBgfxScene::TextTarget text_target;
    text_target.canvas = frame.text;
    text_target.glyphs = frame.glyphs;
    const ProjectGraphBgfxScene::Stats stats = ProjectGraphBgfxScene::build(
        frame.shapes, frame.atlas, text_target, this->scene_index, view);
    // Text still waiting for glyph distance fields (first frames only).
    return stats.text_deferred > 0;
}

// The embedded window and its container fill the graph: their mouse and wheel
// positions match graph-local coordinates. The graph alone owns activation,
// dragging and keyboard navigation, and suppresses duplicate native/container
// presses.
void ProjectGraphBgfxViewport::canvasInputEvent(QEvent *event)
{
    QCoreApplication::sendEvent(this->graph, event);
}

bool ProjectGraphBgfxViewport::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != this->container)
        return QObject::eventFilter(watched, event);
    switch (event->type())
    {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseMove:
        case QEvent::MouseButtonDblClick:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
            canvasInputEvent(event);
            return true;
        default:
            return QObject::eventFilter(watched, event);
    }
}
