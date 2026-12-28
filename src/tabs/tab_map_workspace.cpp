#include "tabs/tab_map_workspace.h"

#include "map/render/map_render_diagnostics.h"
#include "common/_sizes.h"
#include "map/core/gui_available_map_provider_directory.h"
#include "map/core/map_provider_selector.h"
#include "map/core/map_symbology_slider.h"
#include "tabs/tab_map_editor_container.h"
#include "tabs/map_mode_tool_panel.h"
#include "tabs/map_mode_tab_bar.h"
#include "tabs/map_workspace_viewport_page.h"
#include "tabs/tab_map_monitor_container.h"
#include "drainage/rainfall_selection_panel.h"
#include "drainage/storm_editor_panel.h"
#include "drainage/storm_inspector.h"
#include "drainage/storm_inspector_dock.h"
#include "drainage/storm_monitor_panel.h"
#include "drainage/storm_result_view.h"
#include "drainage/storm_store.h"
#include "services/hydrology_server_client.h"

#include <QDebug>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

#include <algorithm>

MapWorkspaceWidget::MapWorkspaceWidget(MapEditorContainer *editor,
                                       MapMonitorContainer *monitor, QWidget *parent)
    : QWidget(parent)
{
    Q_ASSERT(editor != nullptr);
    Q_ASSERT(monitor != nullptr);
    this->monitor_controller = monitor;
    this->editor_controller = editor;
    this->shared_map = monitor->getMap();
    Q_ASSERT(this->shared_map == editor->getMap());
    this->monitor_tools = monitor->toolPanel();
    this->editor_tools = editor->toolPanel();
    Q_ASSERT(this->monitor_tools != nullptr);
    Q_ASSERT(this->editor_tools != nullptr);
    Q_ASSERT(monitor->mapViewport() != this->monitor_tools);
    Q_ASSERT(editor->mapViewport() != this->editor_tools);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // The single native map viewport stays visible across all five map modes.
    // The monitor controller remains a hidden logic-only widget.
    this->viewport_page = new MapWorkspaceViewportPage(
        monitor, this->monitor_tools, monitor->mapViewport(), this);
    layout->addWidget(this->viewport_page);
    // Keep the map viewport on the SAME page for all five modes.
    // Only the left panel switches. Never remove/reparent the native surface.
    this->mode_tool_stack = new QStackedWidget(this->viewport_page);
    this->viewport_page->layout()->removeWidget(this->monitor_tools);
    editor->QWidget::layout()->removeWidget(this->editor_tools);
    this->mode_tool_stack->addWidget(this->monitor_tools);
    this->mode_tool_stack->addWidget(this->editor_tools);
    createDrainageTools();
    this->mode_tool_stack->addWidget(this->drainage_monitor_tools);
    this->mode_tool_stack->addWidget(this->drainage_editor_tools);
    this->management_tools = new MapModeToolPanel(
        editor->managementControls(), Sizes::SidebarMapEditLeftWidth,
        MapModeToolPanel::ScrollbarWidthPolicy::Fixed, true, this->mode_tool_stack);
    this->mode_tool_stack->addWidget(this->management_tools);
    static_cast<QHBoxLayout *>(this->viewport_page->layout())->insertWidget(0, this->mode_tool_stack);
    this->viewport_page->setSidebarWidget(this->mode_tool_stack);
    this->mode_tool_stack->setCurrentIndex(0);
    // The editor is a hidden interaction controller; it owns no visible map.
    editor->setParent(this);
    editor->hide();
    monitor->setEditorInputCanvas(editor->inputCanvas());

    // One authoritative MapModel follows its workspace-owned viewport.
    this->shared_map->model()->setParent(this);

    this->editor_tools->setModeSelector(createModeSelector(DistributionEditor));
    this->monitor_tools->setModeSelector(createModeSelector(DistributionMonitor));
    this->management_tools->setModeSelector(createModeSelector(MapManagement));
    this->drainage_monitor_tools->setModeSelector(createModeSelector(DrainageMonitor));
    this->drainage_editor_tools->setModeSelector(createModeSelector(DrainageEditor));
}

MapWorkspaceWidget::~MapWorkspaceWidget()
{
    // Editor closures contain pointers into the shared monitor viewport.
    // Dispose of the editor controller before the viewport and its bgfx
    // native window, irrespective of QObject child insertion order.
    if (this->editor_controller != nullptr && this->monitor_controller != nullptr)
    {
        this->editor_controller->activateSharedSurface(false);
        this->monitor_controller->setEditorMode(false);
    }
    if (this->monitor_controller != nullptr)
    {
        this->monitor_controller->setDrainageTools(nullptr, nullptr, nullptr);
        this->monitor_controller->setEditorInputCanvas(nullptr);
    }
    delete this->editor_controller;
    this->editor_controller = nullptr;
}

void MapWorkspaceWidget::setMapFullscreen(bool fullscreen)
{
    // Hiding a tool panel *inside* QStackedWidget leaves the stack's
    // width reserved and produces a blank strip beside the native map.
    // Hide the entire sidebar stack so QHBoxLayout expands the viewport.
    this->viewport_page->setMapFullscreen(fullscreen);
}

MapWorkspaceWidget::Mode MapWorkspaceWidget::currentMode() const
{
    return this->selected_mode;
}

bool MapWorkspaceWidget::isDistributionEditorActive() const
{
    return currentMode() == DistributionEditor;
}

bool MapWorkspaceWidget::isDistributionMonitorActive() const
{
    return currentMode() == DistributionMonitor;
}

bool MapWorkspaceWidget::isDrainageActive() const
{
    return currentMode() == DrainageMonitor || currentMode() == DrainageEditor;
}

StormInspectorDock *MapWorkspaceWidget::createStormInspectorDock(QWidget *parent)
{
    return new StormInspectorDock(this->storm_inspector, this->storms, parent);
}

MapWidget *MapWorkspaceWidget::activeMap() const
{
    return this->shared_map;
}

MapModel *MapWorkspaceWidget::activeModel() const
{
    MapWidget *map = activeMap();
    return map != nullptr ? map->model() : nullptr;
}

MapModeToolPanel *MapWorkspaceWidget::activeToolPanel() const
{
    switch (currentMode())
    {
    case DistributionMonitor:
        return this->monitor_tools;
    case DistributionEditor:
        return this->editor_tools;
    case DrainageMonitor:
        return this->drainage_monitor_tools;
    case DrainageEditor:
        return this->drainage_editor_tools;
    case MapManagement:
        return this->management_tools;
    }
    return nullptr;
}

void MapWorkspaceWidget::setCurrentMode(int index)
{
    if (MapWorkspace::modeInfo(index) == nullptr)
        return;
    if (static_cast<int>(this->selected_mode) == index)
        return;

    {
        const MapRenderDiagnostics::Scope timing(
            MapRenderDiagnostics::Counter::WorkspaceModeSwitch);
        const bool was_editor_input = this->selected_mode == DistributionEditor
            || this->selected_mode == MapManagement;
        const bool editor_input = index == DistributionEditor || index == MapManagement;
        const bool management = index == MapManagement;
        const bool basemap_only = !MapWorkspace::rendersDistributionNetwork(index);
        // Map Management has no such slider and shows the map as it is.
        this->monitor_controller->setBasemapBackgroundOpacity(
            index == DrainageMonitor ? this->drainage_monitor_background
            : index == DrainageEditor ? this->drainage_editor_background : 0);

        // Synchronously retire editor callbacks before another mode can use
        // the shared native window. The monitor controller owns navigation in drainage modes;
        // management reuses editor input only for cache rectangle selection.
        if (this->selected_mode == DrainageMonitor || this->selected_mode == DrainageEditor)
            this->monitor_controller->setDrainageTools(nullptr, nullptr, nullptr);
        if (was_editor_input && !editor_input)
            this->editor_controller->activateSharedSurface(false);
        if (editor_input)
        {
            this->editor_controller->setManagementActive(management);
            this->monitor_controller->setEditorMode(true);
            if (!was_editor_input)
                this->editor_controller->activateSharedSurface(true);
            this->monitor_controller->setBasemapOnly(basemap_only);
        }
        else
        {
            this->monitor_controller->setEditorMode(false);
            this->monitor_controller->setBasemapOnly(basemap_only);
        }

        if (index == DrainageMonitor || index == DrainageEditor)
        {
            this->storms->activate();
            applyDrainageMode(index);
            this->monitor_controller->setDrainageTools(
                index == DrainageEditor ? this->storm_editor->areaTools() : nullptr,
                this->storm_result, this->storms);
        }

        // Changing modes moves only the tools, NEVER the viewport or its
        // native surface. Drainage is an imagery/terrain-only render profile.
        this->mode_tool_stack->setCurrentIndex(index);
        this->selected_mode = static_cast<Mode>(index);
        for (QTabBar *tab_bar : this->mode_tabs)
        {
            if (tab_bar->currentIndex() != index)
                tab_bar->setCurrentIndex(index);
        }
        emit currentModeChanged(index);
    }
    if (MapRenderDiagnostics::enabled())
    {
        qInfo() << "map workspace mode" << MapWorkspace::modeInfo(index)->title
                << "(diagnostics: AOWIS_MAP_RENDER_DIAGNOSTICS=1)";
        MapRenderDiagnostics::reportNow();
    }
}

QWidget *MapWorkspaceWidget::createModeSelector(Mode mode)
{
    QWidget *selector = new QWidget();
    QVBoxLayout *layout = new QVBoxLayout(selector);
    layout->setContentsMargins(3, 4, 3, 5);
    layout->setSpacing(2);

    // Five compact icon tabs share the existing map sidebar.
    // The full mode name remains visible beneath the icon tabs.
    QTabBar *tabs = new MapModeTabBar(selector);
    tabs->setObjectName(QStringLiteral("mapModeTabs"));
    tabs->setAccessibleName(tr("Map modes"));
    tabs->setExpanding(true);
    tabs->setUsesScrollButtons(false);
    tabs->setIconSize(QSize(26, 26));
    for (const MapWorkspace::ModeInfo &description : MapWorkspace::Modes)
    {
        const QString title = tr(description.title);
        const int index = tabs->addTab(QIcon(QString::fromUtf8(description.icon_resource)), QString());
        tabs->setTabToolTip(index, title);
        tabs->setTabWhatsThis(index, title);
    }
    tabs->setCurrentIndex(mode);
    layout->addWidget(tabs);

    QLabel *title = new QLabel(tr(MapWorkspace::Modes[mode].title), selector);
    title->setAlignment(Qt::AlignCenter);
    QFont title_font = title->font();
    title_font.setBold(true);
    title->setFont(title_font);
    layout->addWidget(title);

    // The distribution modes have theirs in the map navigation controls.
    if (mode == DrainageMonitor || mode == DrainageEditor)
    {
        layout->addWidget(createProviderSelector(this->shared_map, selector));
        layout->addWidget(createBackgroundSlider(mode, selector));
    }
    else if (mode == MapManagement)
        layout->addWidget(createProviderSelector(this->editor_controller->inputCanvas(), selector));

    connect(this, &MapWorkspaceWidget::languageChanged, selector, [tabs, title, mode] {
        tabs->setAccessibleName(tr("Map modes"));
        title->setText(tr(MapWorkspace::Modes[mode].title));
        for (int index = 0; index < tabs->count(); ++index)
        {
            const QString text = tr(MapWorkspace::Modes[index].title);
            tabs->setTabToolTip(index, text);
            tabs->setTabWhatsThis(index, text);
        }
    });
    this->mode_tabs.append(tabs);
    connect(tabs, &QTabBar::currentChanged, this, &MapWorkspaceWidget::setCurrentMode);
    return selector;
}

QWidget *MapWorkspaceWidget::createProviderSelector(QWidget *keyboard_focus_target, QWidget *parent)
{
    MapProviderSelector *selector = new MapProviderSelector(
        this->shared_map->model(), &guiAvailableMapProviderDirectory(), parent);
    connect(selector, &MapProviderSelector::selectionRequested,
            this, &MapWorkspaceWidget::providerSelectionRequested);
    connect(selector, &MapProviderSelector::shortcutActivated, this, [this, keyboard_focus_target]
    {
        this->shared_map->focusAfterShortcut(keyboard_focus_target);
    });
    return selector;
}

QWidget *MapWorkspaceWidget::createBackgroundSlider(Mode mode, QWidget *parent)
{
    QWidget *controls = new QWidget(parent);
    QVBoxLayout *layout = new QVBoxLayout(controls);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(2);
    QLabel *label = new QLabel(controls);
    MapSymbologySlider *slider = new MapSymbologySlider(0, 100, 0, QString(), QStringLiteral(" %"), controls);
    slider->setObjectName(QStringLiteral("mapBackground"));
    label->setBuddy(slider);
    layout->addWidget(label);
    layout->addWidget(slider);
    const auto retranslate = [label, slider]
    {
        label->setText(tr("Background map"));
        slider->setAccessibleName(tr("Background map"));
        slider->setDescription(tr("Fades the background map so that what is drawn on it stands out. Far left shows the map as it is."));
    };
    retranslate();
    connect(this, &MapWorkspaceWidget::languageChanged, slider, retranslate);
    connect(slider, &QSlider::valueChanged, this, [this, mode](int percent)
    {
        (mode == DrainageMonitor ? this->drainage_monitor_background : this->drainage_editor_background) = percent;
        if (this->selected_mode == mode)
            this->monitor_controller->setBasemapBackgroundOpacity(percent);
    });
    return controls;
}

void MapWorkspaceWidget::createDrainageTools()
{
    this->hydrology = new HydrologyServerClient(this);
    this->storms = new StormStore(this->hydrology, this);
    this->storm_result = new StormResultView(this->hydrology, this->storms, this);
    this->storm_monitor = new StormMonitorPanel(this->storms, this->storm_result);
    this->drainage_monitor_tools = new MapModeToolPanel(
        this->storm_monitor, Sizes::SidebarMapEditLeftWidth,
        MapModeToolPanel::ScrollbarWidthPolicy::Fixed, true, this->mode_tool_stack);
    this->storm_editor = new StormEditorPanel(this->storms);
    this->drainage_editor_tools = new MapModeToolPanel(
        this->storm_editor, Sizes::SidebarMapEditLeftWidth,
        MapModeToolPanel::ScrollbarWidthPolicy::Fixed, true, this->mode_tool_stack);
    // Shared by both modes; its dock takes it over.
    this->storm_inspector = new StormInspector(this->storms, this->storm_result, this);
    this->storm_inspector->hide();
    connect(this->storms, &StormStore::created, this, [this]
    {
        emit stormInspectorRequested();
        this->storm_inspector->focusName();
    });
    connect(this->monitor_controller, &MapMonitorContainer::stormClicked, this, [this](const QString &id)
    {
        this->storms->select(id);
        emit stormInspectorRequested();
    });
    connect(this->monitor_controller, &MapMonitorContainer::stormCellClicked,
            this, &MapWorkspaceWidget::stormInspectorRequested);
    connect(this->storm_monitor, &StormMonitorPanel::stormPicked, this, &MapWorkspaceWidget::showPickedStorm);
    connect(this->storm_editor, &StormEditorPanel::stormPicked, this, &MapWorkspaceWidget::showPickedStorm);
    connect(this->storm_editor, &StormEditorPanel::resultOpacityChanged, this,
            [this] { applyResultOpacity(this->selected_mode); });
    connect(this->storm_monitor, &StormMonitorPanel::resultOpacityChanged, this,
            [this] { applyResultOpacity(this->selected_mode); });
}

void MapWorkspaceWidget::applyDrainageMode(int index)
{
    // The Monitor shows one storm, the Editor lets the user pick any on the map.
    this->storm_inspector->setEditable(index == DrainageEditor);
    this->storms->setOutlinesWanted(index == DrainageEditor);
    applyResultOpacity(index);
}

void MapWorkspaceWidget::applyResultOpacity(int index)
{
    using Detail = StormResultView::Detail;
    // Each mode has its own slider: a faint background for drawing does not
    // make the Monitor's result faint.
    if (index == DrainageMonitor)
    {
        this->storm_result->setOpacityPercent(this->storm_monitor->resultOpacity());
        this->storm_result->setDetail(Detail::Full);
    }
    else if (index == DrainageEditor)
    {
        const int percent = this->storm_editor->resultOpacity();
        this->storm_result->setOpacityPercent(percent);
        this->storm_result->setDetail(percent > 0 ? Detail::Heatmap : Detail::Hidden);
    }
}

void MapWorkspaceWidget::showPickedStorm()
{
    emit stormInspectorRequested();
    const QList<Storm> &storms = this->storms->storms();
    const auto picked = std::find_if(storms.cbegin(), storms.cend(),
        [this](const Storm &storm) { return storm.id == this->storms->selectedId(); });
    if (picked == storms.cend() || !picked->bounds)
        return;
    CoordinateWGS84 minimum, maximum;
    minimum.longitude_deg = picked->bounds->west;
    minimum.latitude_deg = picked->bounds->south;
    maximum.longitude_deg = picked->bounds->east;
    maximum.latitude_deg = picked->bounds->north;
    const MapModel *model = this->shared_map->model();
    const QSize viewport = this->shared_map->size();
    const QRectF area = QRectF(model->screenFromWgs84(minimum, viewport),
                               model->screenFromWgs84(maximum, viewport)).normalized();
    // Comparing storms of one place must not move the map; a storm elsewhere,
    // or only a speck at this zoom, would not be seen.
    constexpr double SmallestVisibleSize = 40.0;
    if (area.intersects(QRectF(QPointF(), QSizeF(viewport)))
        && std::max(area.width(), area.height()) >= SmallestVisibleSize)
        return;
    this->shared_map->fitViewToBounds(minimum, maximum, 0.0, 0.0);
}

void MapWorkspaceWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        emit languageChanged();
}
